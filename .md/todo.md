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
- [ ] A2 Lists collected in prepare, not in `Render`: lights (`RealtimeLightingPipeline::CollectLights`), light
  probes and groups, spatial manipulators and warp volumes, particle emitters' draw data (32 sites;
  `PrepareTexture` writes), far building meshes.
- [ ] A3 UI: `UIRenderer::Render` and `UILayout::Resolve` walk Canvas/UIObject/UIText while recording (~540
  lookups a frame). Resolve the layout in prepare into a UI draw list that the overlay pass replays.
- [ ] A4 Mesh render state, the largest piece: the back half reads 27 Mesh members (instance ranges, blocks,
  data and buffer, LOD band, bounds, flags), the front half 58. `Mesh` publishes an immutable
  `MeshRenderState`, replaced when its configuration or geometry revision changes; frame items hold it and
  the packet keeps it alive. Instance arrays copy-on-write (a streaming edit makes a new array; the packet
  keeps the old one). Back-half members first (they gate B1).
- [ ] A5 Materials and textures: material records (155 reads in the front half) resolved per material
  revision in prepare (`m_renderMaterialCache` exists), so recording reads records only. `Texture::Prepare` /
  `GetGraphicsTexture` at record time become texture handles resolved in prepare; the packet keeps the GPU
  textures alive across the next prepare's streaming swap.
- [ ] A6 Terrain draws: `PrepareTerrainMaterial` looks up Terrain, TerrainBatchAppearance and TerrainManager
  per terrain draw (~400 a frame), and terrain draws are never retained (~200 rebuilds a pass). A per-cell
  terrain draw record built in prepare when the cell or its paint changes.
- [ ] A7 Renderer state with one owner each. Prepare and recording share `SceneRenderer` members: the spatial
  index and bounds cache (rebuilt in `PrepareSpatialBounds`, queried by `Render`), the static item cache,
  retained draws, the persistent instance pool and batches, the frame upload buffers
  (`SelectNativeFrameBuffers`), texture footprints. Each is built in prepare and handed over in the packet
  (spatial index: two alternating copies or an immutable snapshot) or owned by recording. Written down as a
  table in `SceneRenderer.h`, asserted by thread in debug builds.
- [ ] A8 Lifetime: after A1-A7 the packet holds no component pointers (object ids for diagnostics only), so a
  commit in the next prepare may destroy objects; GPU buffers and textures stay alive through the packet
  (`meshBuffers`) until the render thread releases it.

**B. The stages run beside each other.**
- [ ] B1 Recording on its own thread; the next update starts once the front half is done, beside the back
  half and the shadow pass (needs A1, A2, A4 back half, A7). About −3 ms. Replaces the shelved experiment in
  git stash "2.8 pipelined recording experiment" (its fences were needed only because state was shared;
  findings in todo_history.md "2026-12-06").
- [ ] B2 The front half packet-only too (A3, A5, A6, rest of A4): update + prepare of frame N+1 beside
  recording of frame N. Frame ≈ max(update + prepare 8.2, recording 9.0).
- [ ] B3 Hand-over and pacing: a one-deep queue between simulation, recording and the render thread with
  back-pressure (no stage two frames ahead); per-stage busy and idle time in the bench (`stage_idle_ms`), so
  the limiting stage is one number per frame.
- [ ] B4 Input latency (user decision before B2 ships): one more frame between input and image. The camera in
  the packet (A1) can be re-read from the newest input just before recording (late latch) for mouse look.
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
- [ ] C3 Update: terrain streaming decisions (`TerrainManager::Update` ~1 ms, far objects 0.75) as a job that
  publishes add/remove requests; physics `PrepareStep` only for bodies marked changed; worker-safe component
  updates in larger parallel segments. Building colliders: each near building builds an ~18k-triangle mesh
  collider (`EnsureBody` + `PrepareStep` ~7 % of the thread); box shapes for walls and floors need a user
  decision.
- [ ] C4 Allocations: `operator new` is 5.3 % of the simulation thread (per-frame vectors and maps,
  `PreparedDraw` construction); frame arenas for recording scratch.
- [ ] C5 Less loaded: hierarchical far city. Far-mesh cells merged again per ring (256 m → 1 km → 4 km),
  holding the stand-in boxes (63k, always loaded), road kit items and street trees past their near range,
  baked with the city; ~570k placements a frame are tested only to be rejected.
- [ ] C6 DX12 leftovers: shadow batches kept 720 frames create buffers for each new key while streaming
  (`PersistentInstanceBatches::Acquire` ~2.7 %); texture creation is committed (`D3D12TextureFactory::Create`
  2 %, placed like buffers).

**D. GPU and render thread** (once A-C bring the CPU stages to ~8-9 ms, the GPU's 8.3 ms is next).
- [ ] D1 GPU-driven submission: ExecuteIndirect draws (command = draw CBV, visible-list SRV, VBV, IBV, indexed
  args; one call per pipeline/texture run) and bindless textures (indices with the object data); on Vulkan a
  bindless table and one per-frame constant ring in place of `VulkanTextureSystem::Bind` /
  `SetConstantBuffer` hashing (~40 % of its render thread). Render thread 4.7 → ~2 ms, smaller recording.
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
