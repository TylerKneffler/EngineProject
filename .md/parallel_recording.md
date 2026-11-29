# Parallel shadow and camera recording

Goal: record the shadow pass on a worker while the simulation thread records
the camera pass (GameApplication's Prepare step: `RenderSystem::Render` with
`shadowOnly` true, then false). Both run `SceneRenderer::Render`
(SceneRendering.cpp, ~4,000 lines) and its helper subsystems.

Baseline (2026-11-28, 1.5 km FlightTourLow at 25 m/s, nothing else on the GPU):
median 16.67 ms, p95 24.5; simulation thread: update 4.22, scene prepare 2.20,
camera record 4.44, shadow record 2.21 ms; GPU stages ~15.6 ms. Expected gain:
most of the shadow recording, ~2 ms of the simulation thread.

## Shared state written during recording (audit, 2026-11-28)

Only state that both passes (or shared helpers) write matters. Pipelines are
built at start-up; AO, depth pyramid, clouds, virtual texture are camera-only;
the directional shadow cache is shadow-only.

Written by both passes:
- Light data: `m_lightDataMapped`, `m_frameLightCount` (CollectLights runs in
  both), `m_viewAtmosphereFog`.
- Upload paths: `m_frameUploadContexts`, `m_activeFrameUploadContext`,
  `m_activeRenderPassBuffers` / `SelectRenderPassBuffers`,
  `EnsureObjectRenderCapacity` (`m_objectCapacity`, object buffers; the shadow
  pass has its own `m_shadowObjectDataBuffer`), `m_retiredRenderBuffers`.
- Instance caches: `m_persistentInstances` (Register, BeginFrame),
  `m_persistentBatches` (Acquire), `m_automaticInstanceCache`,
  `m_placementLodScaleRanges`.
- Statistics: `m_lastRenderCpuTimings` (both passes add to it),
  `m_lastOrdinaryDrawCount`, `m_lastOrdinaryTriangleCount`,
  `m_screenLodCounts`, `m_screenLodHistory`, `m_screenSerial`.
- Per-view: `m_instanceViewSerial`, `m_instanceViewUses`,
  `m_levelDebugDraws` (the shadow pass writes false), 
  `m_diagnosticOpaqueDepthEqualReady`, `m_recordingNativeCommands`,
  `m_lodFadeViews` (keyed by camera: both passes use the game camera's entry).
- Outside the renderer: recording uploads scene resources lazily (mesh GPU
  buffers, `Material::PrepareTextures`, texture footprints). Two passes doing
  that at once race inside scene components. Largest hazard.

## Plan

1. Map (this document).
2. Per-pass copies of the cheap state. DONE 2026-11-28 for the statistics
   and flags: SceneRenderer::t_shadowPass (thread-local, set by Render) and
   the Pass*() accessors (timings, screen LOD counts, draw/triangle counts,
   upload bytes, occlusion counts, particle portal draws, level debug flag);
   t_recordingNativeCommands per thread. Camera pass keeps the members the
   benchmark/editor read; a shadow pass writes its own copies. Measured
   neutral (camera 4.46 vs 4.44 ms, shadow 2.27 vs 2.21 ms). Still shared,
   for stage 3: light upload (m_lightDataMapped, m_frameLightCount),
   m_instanceViewSerial/Uses, m_screenLodHistory/m_screenSerial,
   m_lodFadeViews, m_diagnosticOpaqueDepthEqualReady.
3. The hard state. DONE 2026-11-28 except the cascade-cache commit:
   - Overlap point (decided): the shadow Render starts on a worker while the
     simulation thread waits; once it has collected lights, prepared and
     committed its cascades and allocated the shadow map, it signals and the
     camera Render starts. Only the shadow pass's later phases (candidates,
     draws, batching, submission) run alongside the camera pass, so light
     upload, object capacity, instance-view serials and pool BeginFrame stay
     single-threaded (they run before the split).
   - Resources: recording does not create mesh/texture GPU resources (frame
     preparation makes them resident; Mesh::GetGraphicsBuffer is a getter);
     texture footprint requests are atomic. No change needed.
   - SceneRenderer::m_recordingMutex (recursive) around: instance batching's
     registrations, tile preparation and pool upload; pool FlushUploads and
     Retire; persistent batch Acquire; the automatic instance cache block;
     placement LOD-range cache; lazy pipeline creation (cull, grass blades,
     GPU load); RetireSceneBuffer (all retired-buffer pushes).
   - Per pass: screen LOD history (PassScreenLodHistory).
   - Measured neutral (camera 4.49, shadow 2.27 ms; draws and instances as
     the baseline).
   - Left for stage 4: commit the cascade cache (now written at the end of
     DirectionalShadowSubmission::Submit, read by the camera pass's cascade
     preparation) at the split point instead; every value it writes is known
     once the cascades are prepared.
4. Shadow recording on a worker while the camera records. DONE 2026-11-28,
   scene setting `parallelShadowRecording` (default off;
   ENGINE_PARALLEL_SHADOW_RECORDING=0/1 overrides; editor: Visibility).
   - GameApplication's Prepare runs the shadow Render on std::async with
     Scene::ReadDelegate (the worker passes the owner-thread asserts) and
     SceneRenderer::t_shadowPreparedSignal; Render fires it at the split
     (after the cascade block) or on any exit, having committed the cascade
     cache (DirectionalShadowSubmission::CommitCascadeCache) so the camera
     pass reads this frame's tiles. The simulation thread then records the
     camera pass and joins the worker.
   - Found by the first run (crash): the renderer keeps the active render
     pass buffer set in members (m_objectDataBuffer, m_shadowObjectDataBuffer,
     their mappings, m_objectCapacity, upload caches) and every Render
     exchanged in its own set, swapping the shadow buffers out from under
     the worker. The passes write disjoint halves of a set, so the camera
     pass now keeps the shadow pass's set (t_shareRenderPassBuffers). Also
     per pass now: the view render item scratch. More locks: cluster
     lighting, pass buffer selection, pool BeginFrame, the material section
     of the draw loop, terrain sun shadow map, material shader caches.
   - Known leftovers: CollectLights in both passes writes the same light
     data into one mapped buffer (identical values, still a race); if
     BeginDepthOnlyPass fails after the early commit the cache claims tiles
     that were not drawn.
   - Measured (same build, A/B): simulation thread command record 7.46 ->
     5.87 ms, handoff wait 10.2 -> 8.6, but frame median 17.6 vs 17.7 ms:
     the frame is GPU-bound (detail geometry ~14.5 ms) so the freed CPU
     time does not show. Camera record rises 4.64 -> 5.41 (material lock
     contention). Worth enabling once GPU work drops below the CPU.

## Open: random shadows (2026-11-28)

With parallel recording on, large shadows with no caster appeared on the terrain (a dark oval
on open grass with dithered edges; user screenshot); a run with
ENGINE_PARALLEL_SHADOW_RECORDING=0 showed none. Default turned back off. Suspects, unaudited:
- `SceneRendererGeometrySubmission::SubmitGeometry` builds `InstanceData::slices` and the
  editor selection buffer of a mesh on first use, outside the recording mutex (only the
  Retire calls are locked); both passes can do it for the same mesh at once.
- Per-mesh or per-placement state written during recording (runtime LOD state, fades) that
  the other pass reads.
- Light data: CollectLights in both passes writes one mapped buffer.
Also check the distant tree flicker reported the same day (top right at the route start).

Resolved (2026-11-28): SubmitGeometry now holds the recording mutex for instanced meshes (slice
rebuild and binds); with it the user saw no random shadows, and parallel recording is on by
default again.
