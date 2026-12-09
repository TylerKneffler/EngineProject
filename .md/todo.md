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
  - Profile (2026-12-07, RTX 4090, DX12 Midtown, recording threads' own samples,
    `.local/routes/fly/c1/render_profile.txt`): camera pass ~7.9 ms: `SceneInstanceBatching::Prepare` 17 %,
    group gather 14 %, job waits 10 %, `TrackBuffer` 6.6 %, instance tile preparation 5 %, PreparedDraw
    resize/value-init 4.4 %, submit 4-5 %. Shadow pass ~6.8 ms: `DirectionalShadowSubmission::Submit` 29 %,
    cascade preparation 16 % (caster signature walks 15 %), batching 17 %, persistent batch `Acquire` 14 %.
  - [x] Shadow caster signatures (`ShadowCascadeContent`, far region grid) in 128-item chunks on the
    render jobs, partial sums added (order-independent, same result; `ENGINE_PARALLEL_SHADOW_CONTENT=0`
    serial). Shadow recording 6.84 / 6.93 → 5.68 / 6.18 ms, frame 10.19 / 10.43 → 9.67 / 10.08 ms
    (interleaved pairs, normal-view frames).
  - [x] Each redrawn cascade its own job (2026-12-07): child packets (`GraphicsCommandPacket::AppendPacket`,
    replayed inline in cascade order), automatic groups record into the job's packet
    (`t_shadowCascadeContext`); needs hoisted culls. `ENGINE_PARALLEL_SHADOW_CASCADES=0` serial. No gain:
    73 % of frames redraw one cascade and the cascade draw loop is only ~0.3 ms; frames with 2 cascades
    submit 3.36 vs 3.33 ms. Kept for frames that redraw every cascade (cuts, fast turns).
  - [ ] The shadow cost is the hoisted culls' serial replay: 1.2-1.8 ms for ~630-790 groups (~2 us each)
    after a 0.15 ms parallel gather; deferred culls 0.15 ms. The replay builds batches and calls
    `PersistentInstanceBatches::Acquire` under the shared recording lock (the camera pass takes it too).
    Next: per-item results (deferred cull slots, counters) and a lock per batch key, so the replay runs on
    the jobs; then the same for the camera pass's group loop.
    - [x] Shadow batches prefetched in the parallel gather (lookup and tile compare on the workers, as the
      camera pass; the gather now gets the group's pipeline; `ENGINE_SHADOW_BATCH_PREFETCH=0` off):
      shadow submission 1.72 / 1.60 → 1.51 / 1.56 ms (2026-12-07).
    - [x] The per-range recording lock (`pipelineLock`) held only for the first pipeline compiles, not to
      the end of the range (it made the camera and shadow batch loops take turns); Acquire, buffer
      creation and the reference cull lock again. `ENGINE_NARROW_BATCH_LOCK=0` old scope. Shadow
      recording 5.32 / 5.43 → 5.20 / 5.39 ms, frame 9.54 / 9.81 → 9.46 / 9.66 ms (near noise).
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
  - [x] `BuildingFarMeshes::Run`: building index and per-cell lists rebuilt only when the BuildingAssembly
    list or the enabled set changes, object lookups only after the list changed (2026-12-06). Frame within
    noise (12.69 vs 12.50 / 12.83 ms); ref views wind only.
  - [x] `Texture::StreamFrame`: the per-texture demand pass runs on the render jobs, counts gathered after
    it in registry order (2026-12-06; `ENGINE_TEXTURE_STREAM_PARALLEL=0` serial). prepare_assets 0.68 →
    0.42 ms, scene_prepare -0.3-0.5 ms; frames 12.17 / 11.75 vs 11.89 / 12.16 ms (noise), all runs of the
    session now under 12.5 ms median. Ref views wind only.
  - [x] Building builds off the frame's path (2026-12-07). `ENGINE_PREFAB_LOAD_PROFILE=1` over the Midtown
    loop: scene graphics preparation was 1036 ms, 849 ms of it `BuildingAssembly` (110 builds, up to 79 ms a
    frame): streamed furnishing draws 307 (mesh uploads on taking a read mesh), `AssembleBuilding` 187,
    `DrawParts` 92, colliders 69 (7 builds, up to 26 ms), shadow proxy 62. Now: part meshes read by
    `InstancedPartDraws`' reader thread get their vertex buffer there where the factory allows it (DX12;
    `ENGINE_PART_MESH_WORKER_BUFFERS=0`); a building keeps its placements until a setting changes
    (`ENGINE_BUILDING_PLACEMENT_CACHE=0`); running, placements are assembled on a job and the building
    builds when they arrive, its far mesh drawing it meanwhile (`ENGINE_BUILDING_ASYNC_ASSEMBLY=0`). Graphics
    preparation 764 ms over the loop; 2 pairs vs all three off: `prepare_graphics_ms` mean 0.28/0.33 vs
    0.45/0.62, p99 6.8/8.9 vs 12.7/18.6; frame medians 11.31/11.66 vs 11.40/12.44 ms. Ref views unchanged.
    Bench frames now carry `texture_evictions_total` / `texture_stream_upload_mib_total` (the loop evicts
    ~105 textures and uploads ~150 MB in 600 frames: streaming does not thrash; `UploadMipTail` in the
    profile is the load).
  - Spike frames left (`scene_prepare_ms` > 12, ~8 % of frames, frame p95 ~21 ms): frame items +4 ms
    (instances updated 84 vs 4), graphics +3 (`SharedPrefabParts::Attach` creating a new shared part loads
    its material and textures in place, 130 ms over the loop; `DrawParts` 107; colliders), commit +2.4,
    prefabs +1.5, update +1.8.
  - [x] Frame items' spike half (2026-12-07): bench frames now carry the item timers
    (`prepare_item_{validation,textures,shaders,mesh_state,lod,bounds}_ms`). In spike frames 3 of the 4 extra
    ms were `FillMeshDrawConfig` → `Mesh::GetTextureUvWorldScale`, measuring every triangle of a mesh at its
    first draw (vehicles 2-5 ms, merged far meshes of ~1M vertices up to 16 ms; 672 ms over the loop). Now
    measured where the geometry is made: `Mesh::LoadFromFile` (mostly loader threads), shared prefab geometry
    (`PrepareGeometry`, worker), building part meshes (reader thread), far mesh merges
    (`Mesh::PrepareTerrainGeometry`, carried in by `SetTerrainGeometry`) (`ENGINE_UV_SCALE_PRECOMPUTE=0`
    off); what is left is measured in 2048-triangle chunks on the render jobs (`ENGINE_UV_SCALE_PARALLEL=0`
    serial). First-draw measuring 672 → 14 ms over the loop. 2 pairs vs both off: frames over 20 ms 23/29 vs
    37/38, frame p95 18.3/20.0 vs 22.4/22.5 ms, `prepare_items_ms` p99 5.3/7.0 vs 13.3/13.0; medians in noise
    (11.46/12.17 vs 11.48/11.86).
  - Checked, no gain (2026-12-07): new shared parts (`SharedPrefabParts::Attach`, ~500 a loop, 100 ms) are
    mostly `Material::LoadFromFile` (75 ms: texture lookups 44, parse 29). Memoizing `Texture::Acquire`'s
    `PathKey` (`std::filesystem::absolute`) and sharing the parsed material tree instead of a deep copy
    changed nothing measurable: ~0.1 ms a call, the multi-ms maxima are preemption. Reverted.
  - Spike frames now (frame > 18 ms, ~8 %): simulation busy 20 vs 9 ms, of it graphics +2.9 (`BuildingAssembly`
    607 ms a loop: furnishing draws, `DrawParts` ~1 ms a build, colliders 7 builds up to 30 ms, shadow
    proxy), update +2.4, prefabs +1.8, commit +1.7, items +1.1; recording +4 beside it.
  - [x] Reused items fill their MeshDrawConfig in one parallel pass after the loop (2026-12-07,
    `ENGINE_PARALLEL_ITEM_CONFIG=0` off): `prepare_items_ms` median 2.38 -> 2.18 ms in two interleaved
    pairs; simulation busy and frame median within noise.
  - [x] Building graphics preparation after the async work (2026-12-07, `ENGINE_PREFAB_LOAD_PROFILE=1`, temporary
    stage timers): `BuildingAssembly` 550-610 ms a loop = furnishing draws 226-274 (`InstancedPartDraws::Build`:
    `SharedPrefabParts::Attach` 147, of it ~500 new shared-part objects 90-108, of that the material load 68:
    texture path lookups 44, parse 25), `DrawParts` 108, shadow proxy 46, shell draws 45-52, doors 25-32. The
    material cost comes in bursts: ~100 new parts in the frame a building's furnishings arrive (up to 21 ms),
    real CPU (`QueryThreadCycleTime` ~3,000 cycles/us), not preemption; each first lookup of a texture path asks
    the filesystem (~0.1 ms). Now a part whose mesh is still loading has its material warmed on the mesh reader
    ahead of the queued reads (`Material::PrewarmFile`: parse, both path lookups, `Texture::Acquire`;
    `ENGINE_PART_MATERIAL_PREWARM=0` off), and the parsed material tree is shared instead of copied. Profiled
    pairs: `BuildingAssembly` 494/499 vs 551/573 ms a loop, worst build 21/27 vs 31 ms; bench pairs: frame p95 and
    frames over 20 ms within noise. Ref views wind only. A per-file texture memo was tried and dropped (misses
    dominate). Left in the burst: `DrawParts` (~1 ms a build, up to 15) and `Attach` bookkeeping per block.
  - [x] `BuildingAssembly::DrawParts` (2026-12-07): grouping the shell's placements by mesh was ~30 compares a
    placement in ordered maps keyed by mesh paths (long shared prefixes); now each placement's mesh is numbered
    once by hash, blocks gathered by (number, block) and the ordered map filled once per distinct key (part
    order unchanged), and floor-kit props are looked up once per name. Profiled: grouping 64 -> 42 ms a loop,
    furnishing loop 35 -> 25 (doors 24 -> 11, the first run's maximum a one-time load). Ref views wind only.
  - [ ] One bench run (of ~25 on 2026-12-07) failed at 9 s, during loading: "Game benchmark failed: Access
    violation - no RTTI data!" (MSVC `__non_rtti_object`: `typeid`/`dynamic_cast` of a dangling polymorphic
    object, e.g. a deleted component in an object's list, `ComponentRegistry::Refresh`). Not reproduced in 13 more.
    `ENGINE_CRASH_FIRST_CHANCE=1` now writes a dump and stack for the first caught access violations; run with it
    when hunting.
  - [x] The whole reused-item refresh in that parallel pass (2026-12-07): the loop copies the cached item (and
    runs queued texture/shader work), the pass refreshes object values, material flags, fades, GPU LOD fields,
    draw config and the mesh state (`Mesh::RenderState`, the item's own mesh), fresh states held in order after.
    Sections measured first: serial loop 1.44 ms of 2.27, render-slot pass 0.44, validation 0.24. Two
    interleaved pairs vs `ENGINE_PARALLEL_ITEM_CONFIG=0` (all serial): `prepare_items_ms` 1.74/1.77 vs 2.52/2.49,
    simulation busy 7.96/7.99 vs 8.76/8.92 ms (medians), frame medians 11.41/11.17 vs 11.55/11.40; reuse counts
    equal; ref views wind only.
  - Checked, no gain (2026-12-07): render-slot lookups on the workers first (misses added serially after):
    `prepare_items_ms` -0.05..0.1 ms, in noise. Reverted.
  - [x] Render-slot cleanup from a scene removal log (2026-12-07): every structure change (most frames while
    streaming) asked `Scene::GetObjectId` for every slot's owner, 2.7 % of the simulation thread. The scene now
    logs removed objects (`Scene::RemovalCursor` / `ForEachRemovedSince`; a whole-scene change or more than 64k
    removals since a cursor answers false and the caller checks everything) and only their slots go
    (`ENGINE_SLOT_REMOVAL_LOG=0` old check). A temporary cross-check over 600+ cleanups found no slot either
    way. Two pairs: `prepare_items_ms` 1.55/1.54 vs 1.83/1.92, simulation busy 7.81/7.94 vs 8.02/8.62 ms.
  - [x] Material record keys hashed on the workers (2026-12-07): `HoldFrameMaterialRecords` was 6.3 % of the
    simulation thread (profile `.local/routes/fly/c4`), the per-material key (~30 fields, two strings, nine
    texture handles; cache misses) serially for every item. Now `MaterialRecordKey` runs per item in parallel,
    the serial loop keeps stamps, shader errors and record builds; materials with a custom reflection
    environment are keyed in the loop (`ENGINE_PARALLEL_MATERIAL_KEYS=0` off). Record builds equal in both
    modes (7.3-7.8k a run). Two pairs: `scene_prepare_ms` 4.44/4.80 vs 4.79/5.16, simulation busy 7.48/7.97 vs
    7.87/8.39 ms (medians).
  - Simulation-thread profile after these (2026-12-07, Midtown loop, 38k samples): frame items 20.7 %
    (incl. helping the parallel passes), `Texture::PublishQueued` 8.3 (StreamFrame 6.9, mip tails 3.0),
    material records 6.3 (now parallel), `TerrainManager::Update` 6.3, terrain records 4.8
    (`BuildTerrainDrawRecord` 3.8), UI overlay draw list 4.4 (the FPS overlay), `operator new` 4.4 (spread:
    largest a per-frame material set in `PrepareRenderFrame` 0.7), `GetObjectId` 2.7 (fixed above),
    `__std_fs_get_stats` 1.7 (once-a-second file stamps: `PrefabLod::LevelCount` 0.5, prefab path resolving
    for spawned doors 0.9), bench `CollectScene` 3.4.
  - [x] Prefab file checks and the overlay draw list (2026-12-07, simulation-thread profiles of the Midtown
    loop): spawning a door asked the file system ~8 times (base path `exists`, two stamp pairs, `absolute`);
    the answers are now kept a second per thread like `PrefabLod::LevelCount`, cleared when the engine writes
    a prefab (`ENGINE_PREFAB_STAT_MEMO=0` asks every time). `SpawnDoors` 2.36 -> 0.66 %, file stats 1.68 ->
    0.53 %. The UI draw list reserves the last list's size and keeps font atlases per resolved font and pixel
    size (a path normalisation per text item before): `BuildDrawList` 4.36 -> 2.52 %. Output unchanged.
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
    - [x] Stage 1, retained records (2026-12-07, RTX 4090, DX12 Midtown loop, two interleaved pairs,
      medians): the parallel unchanged-test is the change list; the serial loop only notes the cached
      entries of unchanged items, one parallel pass copies, refreshes and slots them after the rebuilt ones,
      and each cache entry keeps its render slot (slot cleanup erases the entry when it frees a slot of the
      object), so no slot-map lookup. Shared prefab part objects are `isStatic` (they never move), so their
      test runs on the workers in frames without a prepared hierarchy (most frames while streaming: ~1,430
      serial tests a frame before, 0 now). `prepare_items_ms` 1.80 -> 1.23-1.26 (loop 0.92 -> 0.24, slot
      assignment 0.17 -> 0.05, refresh 0.20 -> 0.45 as it now holds the copy); frame unchanged (recording
      limits). `ENGINE_FRAME_ITEM_DIRTY_LIST=0` old path; `ENGINE_FRAME_ITEM_CHECK=1` looks every slot up
      anyway and logs mismatches and duplicate item keys: 0 over 900 frames; camera-visible items equal in
      both modes (1,511-1,512). New bench fields `prepare_item_loop/refresh/slot_cleanup/slot_assign_ms`,
      `prepare_item_serial_tests`, `prepare_transform_structure_fallback`.
    - [ ] Stage 2: push-style dirty marking (transform, mesh, material, visibility, LOD) instead of the
      polled test, and the per-frame refresh only for marked items (the refresh rewrites every record today:
      fades, material flags, mesh state); then double-buffered records so unchanged ones are not copied.
- [ ] C3 Update: terrain streaming decisions (`TerrainManager::Update` ~1 ms, far objects 0.75) as a job that
  publishes add/remove requests; physics `PrepareStep` only for bodies marked changed; worker-safe component
  updates in larger parallel segments. Building colliders: each near building builds an ~18k-triangle mesh
  collider (`EnsureBody` + `PrepareStep` ~7 % of the thread); box shapes for walls and floors need a user
  decision (hybrid, done below).
  - [x] Physics body check in parallel (2026-12-06): `PrepareStep` asks each body read-only on job workers
    (`RigidBody::CheckBodyUnchanged`, `NeedsTransformSync`) and runs `EnsureBodyIfChanged`/sync serially only
    for the bodies that need it (`ENGINE_PHYSICS_PARALLEL_CHECK=0` = serial). Midtown DX12: `physics_setup_ms`
    0.70 -> 0.16, `simulation_update_ms` 3.25 -> 2.65; PrepareStep 7.2 % -> 2.5 % of the sim thread.
  - [x] Near terrain object layers cached (2026-12-06): `UpdateNearObjects` keeps the loaded cells'
    `TerrainObjectLayer` children (`m_nearLayers`), rebuilt when the layer component revision or the loaded
    cells change, instead of walking every child of every loaded cell each frame. Midtown DX12 (2 pairs vs a
    baseline exe): `simulation_update_ms` 2.58 -> 2.04, `update_objects_ms` 1.37 -> 0.94,
    `stage_simulation_busy_ms` 9.6 -> 9.0 (medians); frame median ~0.1 ms lower (11.6 ms). Ref views unchanged.
  - [x] Building colliders off the scene thread (2026-12-07): a building's collider was 10-30 ms of triangle
    gathering in its build plus 20-50 ms of Bullet BVH in `RigidBody::EnsureBody` (29k / 72k triangles). Now,
    running, `BuildColliders` lists the pieces (paths, matrices) and a job gathers the triangles and builds
    the shape (`RigidBody::PrepareTriangleShape`); the collider object is added when it lands
    (`CollectColliders`) and its `MeshObjectCollider` hands the prepared shape to the body
    (`SetPreparedTriangleShape`, used while mesh, geometry revision and `RigidBody::BodyScale` match).
    `ENGINE_BUILDING_ASYNC_COLLIDERS=0`: in place. EnsureBody for them now < 0.5 ms. Unchanged inputs keep the
    collider (key: placements, furnishings, scale), and a stream rebuild without colliders now removes the
    old object (it stayed before). The loop's two collider builds fall in the bench warm-up: 2 pairs show
    medians in noise (11.42/11.28 vs 12.21/11.37 ms), worst frames 36.5-38 vs 41.7-41.8 ms.
  - Where `TerrainManager::Update` goes now (2026-12-07, Midtown loop on Vulkan, temporary section
    timers, per call during the loop): ~1.9-2.0 ms = distant terrain (`UpdateArchiveMap` → `UpdateFarTerrain`)
    1.4 (node installs 1.0 at ~2.8 nodes a frame, selection 0.27, build preparation 0.07), `StreamCells` 0.35-0.46
    (`TrimMemoryBudget` 0.24: `GetMemoryUsage` walks every far node's mesh though the budget subtracts them
    again), far objects 0.08-0.11, near objects 0.02-0.05. Per distant node install: geometry 0.04, ready
    (`CreateBuffer`/`OnAfterDeserialize`) 0.14 ms; near leaves and object creation are the rest.
  - [x] Distant node selection on a worker (2026-12-07): split, 2:1 balance, seams and build order are
    `TerrainManager::SelectFarNodes` over a snapshot (`FarSelectionInput`); in play it runs as a job and the
    frame applies it when it lands (`ApplyFarSelection`), discarded if a cell's leaves were dropped or the far
    terrain cleared meanwhile (`m_farSelectionGeneration`); editor and loading choose inline.
    `ENGINE_FAR_SELECTION_ASYNC=0` old path. Vulkan pair: main-thread selection 0.265 -> 0.019 ms a frame
    (each choice ~4 ms before, now the snapshot copy); frame medians equal (GPU-bound there). DX12 Low pairs
    (selection rare there): medians 12.87/12.71 vs 12.76/12.67 ms. Captures unchanged. Not run:
    `TerrainManagerTests`, `TerrainFarTileSchedulingTests` (sources not on this PC's `.local/tests`).
  - [x] `TrimMemoryBudget` without far nodes (2026-12-07): `GetMemoryUsage(false)` skips the far-node walk the
    budget subtracted again (trim and the load gate). Vulkan loop: 0.24 -> 0.02 ms a call.
  - [x] Distant node installs prepared on the worker (2026-12-07): the build job runs
    `Mesh::PrepareTerrainGeometry` (winding, bounds, UV scale) and the main thread installs it
    (`SetTerrainGeometry(Prepared&&, static, defer)`) into the node's own static vertex buffer instead of the
    content-hashing `AcquireMeshBuffer`; DX12 creates that buffer on the worker, Vulkan on the main thread
    (device-local, batched upload). `ENGINE_FAR_PREPARED_INSTALL=0` old path. Vulkan loop: 0.28 -> 0.058 ms a
    node, install total 426 -> 219 ms; GPU time and captures unchanged; DX12 Low median 12.7 ms.
  - [x] Hybrid building colliders (user decision 2026-12-07): a piece whose mesh is a closed axis-aligned box
    (`ClosedBox`: every triangle on a bounds face, each face covered 1x or 2x) and furnishing footprints
    collide as `btBoxShape`s in a compound with one BVH of the remaining triangles
    (`RigidBody::PrepareBoxesAndTriangles`); non-uniform body scale or `ENGINE_BUILDING_BOX_COLLIDERS=0` = all
    triangles. Midtown: 1,722 and 634 boxes for the 2 near buildings, 28 % of their triangles. Test
    `BuildingAssemblyTests` (`TestHybridColliders`): rays on a turned tenement agree with its triangles
    2842/2842. The BrickTenement kit yields only `corner_inner` (corner_outer and roof_slab lack a bottom,
    partitions their ends).
  - [ ] Left: near leaf installs on Vulkan (~0.3 ms, no worker vertex buffers there); 72 % of collider
    triangles are walls with window or door openings (would need per-piece box decomposition); A/B timing of
    C3 on the fast machine.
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
  - RTX A2000 Laptop, Midtown loop, 2026-12-07, frame / GPU medians: Vulkan default 76.1 / 74.4 ms,
    Vulkan Low 68.5 / 66.7, DX12 default 33.8 / 34.1, DX12 Low (`ENGINE_QUALITY_PRESET=3`, render scale 0.5)
    12.6 / 12.7 (p95 15.0). Only `DX12GameRenderer` implements `ApplyRenderScale`: Vulkan draws full size
    whatever the preset says. Vulkan ambient occlusion is 20.6 ms against 0.5 on DX12 (terrain 18.6 vs 12.2):
    look at the Vulkan AO pass first.
  - [x] Vulkan GPU-only buffers in device memory (2026-12-07): `VulkanBufferFactory::CreateBuffer` put every
    buffer in host-visible memory (system RAM on a discrete GPU), so compute outputs, the AO depth copy and
    cull lists were read across PCIe. `AccessMode::Default` buffers (not constant buffers, whose bytes
    `SetConstantBuffer` pushes from the CPU) are now device-local, initial data through the upload batcher
    (its barrier now covers all later commands, not only vertex input). `ENGINE_VULKAN_DEVICE_LOCAL_BUFFERS=0`
    old placement; `ENGINE_AMBIENT_OCCLUSION=0` turns AO off for A/B. Midtown loop on Vulkan (this PC):
    frame median 72.9 -> 32.7 ms, GPU 70.9 -> 30.5 (AO 17.3 -> 0.8, terrain 17.6 -> 9.0, shadow 4.8 -> 2.8,
    sky 2.5 -> 0.2), now level with DX12 default (33.8). Same view ("Ruins collapsed view") on/off: same
    content, differences are clouds and shadow edges from scene time (frame times differ 2x); grass_test
    renders normally. Not checked: the editor on Vulkan.
  - [x] Vulkan per-frame upload buffers in ReBAR memory (2026-12-07): `AccessMode::Upload` buffers (not
    constant buffers) take arena ranges in the DEVICE_LOCAL|HOST_VISIBLE type when its heap is >= 1 GiB, up to a
    quarter of that heap (`ENGINE_VULKAN_REBAR_MB` caps it, `ENGINE_VULKAN_REBAR_UPLOADS=0` off), else system
    memory; staging stays in system memory. Midtown loop with the regenerated overgrowth (~950k plants), this PC:
    frame median 56.4 -> 45.8 ms, GPU 45.9 -> 35.3, render thread 34.3 -> 27.1; uses ~256 MB of the 991 MB cap.
  - [x] Vulkan render scale (2026-12-07): `VulkanGameRenderer::ApplyRenderScale` sizes the scene, TAA history and
    bloom images to the scaled extent; composition upsamples. `ENGINE_RENDER_SCALE=0.5` on Midtown: GPU 35.3 ->
    28.1 ms (opaque 17.6 -> 10.8, terrain 8.4 -> 2.9; shadows, independent of render size, unchanged).
    Low preset (`ENGINE_QUALITY_PRESET=3`): frame 45.8 -> 36.7 ms, GPU 35.3 -> 22.5; image upscaled correctly.
    The capture readback buffer is allocated on the last frame; it failed twice with OUT_OF_DEVICE_MEMORY in
    300-frame Low runs (passed in three others), so it now tries every host-visible coherent type, cached
    first, and logs video memory when all fail. Not checked: the editor views with render scale on Vulkan.
  - [x] Cloud march grid divisor (2026-12-07): scene setting `volumetricClouds.resolutionDivisor` (1-4, default
    4, was a fixed 2; inspector "Cloud Resolution Divisor"; `ENGINE_CLOUD_DIVISOR` A/B). Clouds 4.22 -> 1.37 ms;
    Hudson overlook sky at 4 vs 2 differs by mean 1.25/255, no visible change.
  - [x] Vulkan render thread, first part of D1 stage 4 (2026-12-07, benched on the RTX 4090, Midtown loop,
    interleaved pairs, medians): constant buffers in cached host memory (the push-constant copy read
    write-combined memory every draw; `ENGINE_VULKAN_CACHED_CPU_READS=0` off) render thread 11.30 / 10.96 ->
    8.80 / 8.51 ms, frame 13.07 / 12.47 -> 11.35 / 11.19; material-set bind filter (no key build and hash
    when the slots did not change; `ENGINE_VULKAN_BIND_FILTER=0`) render thread 8.49 / 9.14 -> 8.09 / 8.29;
    per-draw buffers as push descriptors (`ENGINE_VULKAN_PUSH_DESCRIPTORS=0`) 8.93 -> ~8.2. Ruins collapsed
    view with all three off vs on: differences are wind in the leaves only. Vulkan now 11.2 ms vs DX12
    10.67 (render thread 8.5 vs 5.5); recording (~9.5 ms) limits most frames on both.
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

1. **Roads finished** ("Road system" below): the city's remaining curb faults (overlapping roadways, highway edges); markings on far
   tiles; curb colliders walked.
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
- [ ] **Towers over 60 m assembled; far building fixes (2026-12-07, user report: walls missing, flat far
  copies, buildings flashing in the street):** done: `city_building_archive.py` assembles the skyline towers
  (3,864 of 4,255; GlassTowerContemporary 245, GlassTowerModernist 289, GlassResidential 1,899); their boxes
  stand in from the archive's "Assembled buildings" (to ~6 km) and the new scene layer "Far skyline", drawn only
  past `TerrainObjectLayer::minimumDistance` 5,500 m (new property, per-block skip in both passes). Cause of the
  street flash: `city_kit_test` module towers (no stand-in, popped in with their cells; one on a 3 x 3 m lot in
  a roadbed at (205, -2710)), dropped on assembled lots. Far meshes keep glass as its own surface with the
  kit's clear glass when the building has an interior.
  - [x] Far meshes shell-only, baked again (apocalypse); distant cells within 1,500 m draw level 2 instead of
    boxes; far meshes actually draw now (they had no GPU buffers). There is a high walk route ("Midtown high
    loop"). Details and benches are in buildings_notes.md "Far meshes".
  - [x] Walk back under 16 ms (2026-12-08, DX12, RTX 4090, 1,800 frames): 28.4 -> 13.7-14.4 ms median, p95
    103 -> 33-35 ms; "Midtown high loop" 25.1 -> 13.8-15.0 ms (first measured 12.3-12.8 / 12.5 while far
    cells were baking again and drew boxes: adding `colliderHeight` changed every far-mesh key, see below). The cost was interior churn on the simulation thread,
    not shadows: the floor window (`FloorsWithin`) shrank with side distance, so walking past a tower rebuilt its
    colliders (tower walls whole, up to 1M triangles, mesh made on the scene thread) and respawned its doors
    (304 collider builds a walk). Now the window is a height band (only the camera's height moves it), wall
    pieces collide only on the window's floors, colliders and interior doors only within `colliderHeight`
    (new property, 12 m) of the camera, and `BuildDoors` keeps door objects whose spots did not change (it
    spawned them all again beside the old ones on every streamed rebuild). Collider builds 304 -> 25.
  - [x] Far-mesh keys: `BuildingFarMeshKey` hashes the building's serialized fields, so adding the
    run-time-only `colliderHeight` changed every key and cells baked again on sight (91 strays in three runs;
    no cell was missing from the bake). Such properties are now left out of the key (list in
    `BuildingFarMeshKey`); the older ones (interior, collider, door distances) can join at the next format
    revision. Checked: walk, high loop and street runs create no cache file.
  - [x] Walk p95 33-35 -> 17.8-18.0 ms (2026-12-08, DX12, RTX 4090, 1,800 frames; median 11.8-12.0 ms). See
    buildings_notes "Walk p95". High loop 13.1 / p95 32.3 -> 12.2 / 30.2 ms.
  - [ ] Walk p95 left (DX12, RTX 4090): GPU shadow refreshes (cascades redrawn 4-5 ms on alternate frames,
    0.4 ms between: GPU busy p95 15 ms against median 11); cell unloads (one commit removes ~110 cell
    subtrees in 25-27 ms, 2-3 a walk); furnishing part lists when an interior opens (`DrawParts` 5-10 ms for
    20-44k floor-kit pieces, could go on a job like the shell's).
  - [ ] High loop p95 30 ms (DX12, RTX 4090): scene prepare spikes in frames 1000-1400 (graphics 12 ms,
    commit 12 ms, prefabs 6 ms mean over the worst 90 frames); not looked into yet.
  - [x] Old far-mesh cache files (2,597, LFS) removed; new bake committed.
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
- [ ] Far-tile road markings: look at them. The distant terrain path now calls `TerrainTrailRoadPaint`, the same function the loaded cells use (2026-12-09). A before/after capture over the Hudson (camera at -1075, 70, -5100, looking along the West Side highway) could not show them: the far stretch is a few pixels at the horizon, and the difference was clouds and water. Needs an open view of a road past the loaded cells (about 1.6 km), and a frame-time check on a far-heavy view.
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
- [ ] Dense traffic on the city's streets (user, 2026-12-07). Through the road kit rows, not
  by merging a street's cars into one mesh: kit vehicles are already instanced per type (one draw per type,
  part and level, GPU level pick and cull per car), so a merged street would lose per-car LOD and culling
  and cost more; draw cost follows vehicle types, not car count. Steps: raise the `ROWS` chances in
  `tools/apocalypse_road_kit.py` (abandoned traffic 0.10 -> ~0.5, parked 0.35 -> ~0.8); maybe a "Jammed
  traffic" group for avenues with tighter spacing, same ~20 types; regenerate the kit and the city's roads
  (`tools/build_apocalypse_city.py`), values stay RoadKit row properties; capture an avenue view on
  Vulkan and note the triangle and instance cost (for the target machine).
  - [x] Rows (2026-12-07): parked 0.8, abandoned 0.5, "Jammed traffic" bumper to bumper on roads with
    4+ travel lanes (6.5 m slots, chance 0.95, jitter 0.25 m, same 20 types); RoadKit row `yaw` turns one-way lanes' cars to face one way.
    Kit and both setting scenes' road rows regenerated (rows only; apocalypse_notes.md phase 2).
    Expected vehicles ~90k -> ~297k city-wide (jammed ~84k).
  - [x] Measured (2026-12-07, RTX 4090, fog off): "Times Square street" on Vulkan 11.6 ms median, 7th Ave
    jammed lane to lane, no overlaps. Midtown loop DX12 frame 10.36 -> 10.63 ms, GPU 7.6 -> 8.3, placement
    triangles drawn 2.4M -> 5.1M, shadow triangles 0.17M -> 0.39M, draws 2,238 -> 2,244 (types, not cars);
    Vulkan 11.19 -> 11.57 ms; world ready 12.2 -> 12.9 s (kit layout at load).
- [ ] Combined prefabs (user, 2026-12-07: "street lamps, lights etc. should be 1 object with a combined
  mesh"). Audit done (apocalypse_notes.md "Prefab parts and scene objects"): already so. Every street
  prefab is one object with one atlas-baked mesh per level and no Light; only booth, shelter and vehicle
  glass (alpha blend) is a second part, and parts are shared scene-wide (`SharedPrefabParts`), so no
  prefab makes objects per placement and merging changes ~0 objects. The per-placement objects are
  streamed colliders, one object per collider per placement near the camera (Midtown loop: ~590
  enabled + ~580 disabled). Proposed, for the user to pick:
  - [x] Compound colliders built (user, 2026-12-07): `TerrainObjectLayer::compoundColliders` (on; inspector
    "Compound colliders", saved only when off; `ENGINE_COMPOUND_COLLIDERS=0` A/B) puts a square's static
    box colliders into one object per body setting, a boxes-only compound (`RigidBody::PrepareBoxesAndTriangles`
    on a `MeshObjectCollider` that now takes a prepared shape without a Mesh); other colliders and sheared
    boxes keep their own objects; `FindColliderPlacement(object, child)` gives a hit's placement.
    `CompoundColliderTests` (bodies rest on both boxes, fall through the gap, scale 1 and 2). DX12 Midtown
    loop, RTX 4090, two pairs: streamed collider objects 803 -> 60, physics 0.54-0.56 -> 0.24-0.25 ms,
    simulation update 1.79-1.86 -> 1.50-1.54, simulation stage busy -0.5 ms. Not checked by hand: walking
    into props in Game.exe. The ~480 disabled items in frame preparation are not colliders (no mesh);
    still open which objects they are.
  - engine (proposal, now built above): `TerrainObjectLayer` collider streaming makes one static body per (layer, collider square)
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
