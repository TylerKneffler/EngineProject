# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

### Screen-space ray tracing and camera effects (started 2026-12-14, engine_notes.md)

- [ ] Screen-space reflections, continue (first version in, engine_notes.md). Done 2026-12-14: hit
  confidence fade (behind-surface tolerance plus depth-edge factor) against banding below an object's base,
  roughness cone blur (5 taps), rough fade from 0.8 x max roughness. Open: check DX11/DX12 on screen;
  measure the 1080p cost on road_test with the GPU idle (the 2026-12-14 runs, +1.5 to +2.7 ms on RTX 4090,
  ran beside a game and do not count); glass; temporal accumulation of the jittered trace.
- [ ] DX12 depth of field costs 2.5 ms against Vulkan's 0.45 ms on grass_test 1080p (RTX A2000 Laptop).
  Suspected cause: depth went to SRV and back per pass; Compose now transitions it once for TAA, DOF and
  motion blur (2026-12-14). Measure DX12 against Vulkan to confirm.
- [ ] Motion blur from the camera's shutter speed: implemented 2026-12-14 on all three backends (camera
  Motion Blur / Strength, project MotionBlur / MotionBlurSamples, reprojection prevVP x inverse(VP)).
  Not captured yet: check on grass_test while turning (--look-yaw), and on DX11/DX12.
- [ ] Depth of field auto focus easing (Focus Speed, 1x1 ping-pong focus target) and bokeh shape (Aperture
  Blades, Blade Rotation): implemented 2026-12-14 on all three backends, not captured yet.

### City frame time regression: distant building shells (found 2026-12-11)

Midtown-loop bench (`.local/apocalypse/bench/ab80.sh`, DX12 1080p, RTX 4090) went from 9.7 ms (Dec 7,
`6de138c0b`) to 25-29 ms. Bisected to `e98fd063e` (Impostor component, building far shells): commit 28 before it
11.6 ms, it 22.7 ms. On main, `ENGINE_BUILDING_SHELLS=0` gives 14.3 ms against 33.7 ms with shells (same session;
the 14.3 vs 9.7 rest is the content added since). The scene sets `BuildingFarMeshes.shellLevel="true"`, so
archive cells not loaded draw facade shells out to `shellMaxDistance` (6 km, was `distantDistance` 1.5 km): about
the whole city as per-cell objects (one per material per cell, terrain-format meshes). Per frame: terrain draws
292 -> 1,862, terrain triangles 4.0 -> 11.1M, static items 2,034 -> 8,979, serial culling tests 0 -> 8,264,
+7.5k scene objects. The cost is mostly CPU (scene prepare 4.7 -> 16.7 ms, camera recording 8 -> 17 ms), GPU
10.7 -> 17.5 ms.

Shell cells now merge into blocks (`shellBlockCells`, 4; 2026-12-12): 27.4 -> 19.9 ms on the Midtown loop,
terrain draws 1,820 -> 648 (shells off: 14.6 ms, same session, RTX 4090). Left of the shells' cost:

- [ ] **Check the shells' triangle count** at range (11M terrain-format triangles a frame): a coarser shell or
  level past ~3 km, or a lower `shellMaxDistance` as the scene's setting.
- [ ] Meanwhile `shellLevel` off in the scene is the quick way back (distant buildings past 1.5 km return to
  stand-in boxes): the user's call.

CPU per-frame work cut (2026-12-12, Midtown loop, DX12 1080p, RTX 4090): the far-building distant pass scans
every cell in reach only when the loaded cells, the camera's 25 m square or the distances change (else only
cells still loading or leaving), far_buildings 4.36 -> 0.93 ms; bridge piers waiting for unloaded ground stop
rebuilding every frame until the loaded cells change (53 of 55 did), content geometry 2.25 -> 0.27 ms. Scene
prepare 12.9 -> 7.8 ms, frame 19.1 -> 16.6-16.9 ms (p95 24-25.5). Now bound by camera recording (~13 ms) and the
GPU (~15 ms). frames.jsonl carries `prepare_content_geometry_ms`, `prepare_building_interiors_ms`,
`prepare_far_buildings_ms`, `prepare_road_kits_ms`, `prepare_scene_commit_ms`. Left, by measured size:

- [ ] **Streaming hitches at speed** (Upper West Side walk, `ROUTE=uws ab80.sh`, 2026-12-12, DX12 1080p, RTX
  4090): inside the Brownstone 12.5 ms median, p95 15.5; the avenues at up to 30 m/s 24-28 ms median, p95 48-63,
  208 frames over 50 ms (max 231 ms, scene prepare 54-140 ms in them) on Columbus, W 72 St and Amsterdam.
- [ ] Bridge and tunnel meshes have no detail levels (1.27M triangles in view on the loop).
- [ ] Foliage LOD0 share, terrain-hidden checks (10x since Dec 7) and VRAM (4.2 -> 10 GB since Dec 7): look
  at why each grew.
  - VRAM at "Times Square street" (Vulkan 1080p, RTX A2000 Laptop 4 GB, 2026-12-14): device geometry arena
    2,560 MB with shells, 1,600 MB with `ENGINE_BUILDING_SHELLS=0` (textures 894 / 1,233 MB). Vulkan failed the
    frame when video memory ran out (DX12 pages out: 119 ms median). Now static buffers and images fall back to
    system memory, and the project's geometry memory budget (`DetailBudgetSettings::geometryBudgetEnabled`)
    pulls the shells' reach in (6,000 -> 1,500 m there; 43 ms median). Headroom stays ~-1.2 GB even at 1,500 m:
    the rest of the near content does not fit 4 GB less the 512 MB reserve.
- [ ] **Vulkan editor: memory grows to 18 GB in Play on the apocalypse scene** (2026-12-14, RTX A2000 Laptop
  4 GB): `Editor.exe --editor-renderer Vulkan`, auto profile of `Apocalypse/manhattan_apocalypse.scene`, private
  bytes 7.2 GB in edit mode -> 19.5 GB after 150 Play frames, frames 2-11 s (scene prepare and simulation, i.e.
  paging; GPU timing invalid). `Basics/default.scene` peaks at 1.1 GB. No `[Vulkan] video memory full` line was
  printed, so the system-memory geometry fallback is not the obvious cause. Compare with a DX12 editor run.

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
- [ ] Phase 1, decals (engine): the `Decal` component and the editor's decal paint tool are done
  (2026-12-10, apocalypse_notes.md "Phase 1"); next is graffiti content (images with alpha, painted with the
  tool). Left: the vertex-shader depth pull and distance fade, decals in instance batches, the decal atlas
  tool, the test scene's decal row; decals on the road test's roads wait on the distant-terrain fault in
  road.md.
- [ ] Doors as objects (user, 2026-12-04): kit modules carry their door leaves as prefabs of their own
  (kit.json `doors`, `BuildingAssembly` makes them runtime objects under the building). Open: a door
  component (open/close, interact) and, for the city's archive buildings (instances, not objects),
  promoting the doors near the player to objects.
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
- [ ] Wrecked towers (user, 2026-12-11: toppled buildings must bend, be gutted and lose chunks, not tip
  rigidly; go-ahead on the style the same day; apocalypse_notes.md "Wrecked towers"): six wrecks
  (`tools/blender/wreck.py`, `tools/apocalypse_wrecks.py`, `Assets/Apocalypse/Wrecks`, their rubble piles
  prefabs of their own, `Scenes/Apocalypse/wrecks_test.scene`) and 90 of them placed in the city by the ruin
  rule's "wrecks" (35 lying on a neighbour); the rigid topple is off. Open: more variants (one model each
  repeats 9-25 times; 820 of 1,418 candidate lots fit none: wider and narrower footprints, an L), vegetation
  on wrecks (look targets 11-13), a clean stair core where a tower is torn open, the supporter crushed where
  a wreck meets its wall (only roof edges are), walking the collision, mesh size (832 MB for the set at 264
  bytes a vertex: commit or regenerate?).
- [ ] Front room (2026-12-11, apocalypse_notes.md "Front room": stoops, railings and entrance steps kept out
  of the roadbed through `BuildingAssembly.frontRoom`): open are a flush entrance for the tenement and loft
  kits (140 entrances within 1 m of a roadbed) and parked cars checked against what stands on the sidewalk.
- [ ] Ruin pass look (captures 2026-12-11; apocalypse_notes.md "City-wide ruin pass"): bigger piles in the
  lot's material on collapsed lots, wall ends by material family, dark interiors (no power), rubble
  under breaches, fog and haze toward look targets 10 and 11.
- [ ] Interiors (`tools/apocalypse_interiors.py`, `tools/blender/interiors.py`, `Assets/Apocalypse/Interiors`):
  221 furniture and fixture prefabs in four sets (Housing, Offices, Grocery, Business) and sample rooms in
  the test scene (views "Room ..."). 2026-12-04: every kit building furnished on every floor (floor kits,
  stair core, doors as objects with saved state, clear glass, wrecked ruin floors; the whole city through
  `tools/apocalypse_interior_rule.py`; apocalypse_notes.md "Interiors in the buildings"). Wall, floor and
  ceiling materials done 2026-12-11 (`tools/apocalypse_interior_surfaces.py`). Open: door leaf texture
  (harsh white four-panel leaves), core ground floor (terrain under the stair, stretched), floor holes in
  ruins, undo for door edits, cost of the city's interiors on the target machine.
- [ ] Street colliders, content choices for the user (apocalypse_notes.md "Prefab parts and scene objects"; the
  engine's compound colliders are built): sidewalk sheds collide as a solid 2.9 x 3.7 x 3.5 m box (you cannot walk
  under them; 39 % of the Midtown loop's colliders): a deck-only box instead; roof units and water tanks (20 %)
  without colliders if roofs are out of reach; optionally glass baked opaque into the body atlas for vehicles
  and booths (~95 shared objects city-wide; loses see-through windows).
- [ ] Remodelling in Blender beyond vehicles (apocalypse_notes.md "Remodelling in Blender", order to
  confirm): street furniture, facade kit detail pieces, roof props and furniture, landmarks.
- [ ] Phase 3, the setting's kits: ruined copies of the facade kits under `Assets/Apocalypse/Kits`,
  overgrowth overlays, the setting's object archive pointed at them.
- [ ] Phase 4, ground and overgrowth, open: lushness paint, dead trees, rubble.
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
- [ ] Vehicles from found models (`tools/apocalypse_vehicle_models.py`; credits in `.md/ATTRIBUTION.md`), open:
  replace the generated stand-ins still used (sedan, compact, SUV, van, pickup) from the downloads in
  `.local/apocalypse/models/` (seven more there, not reviewed; more candidates in `sketchfab_candidates.json`);
  the taxi's grille badge blanked; abandoned variants (heavier dirt, broken glass, flat tyres); raw scans
  (1-2.5 M triangles) need a high-to-low bake; textures are 1024 px from the mirror (the originals need a
  Sketchfab account).

### Bridges and tunnels (plan: `bridges_plan.md`, 2026-12-10)

Phase 1 (flat decks, ramps, girders, pitched kit, Shift-drag heights), the pier kit and the shore-cut water
are done (todo_history.md "Bridges").

- [ ] Piers: an editor step that places a first set along a deck at a spacing (today `tools/apocalypse_test_scene.py`
  places the test overpass's piers; by hand: add an object with `BridgePier` under the deck).
- [ ] Phase 3, markings: done on decks and tunnel roadbeds (`Material::roadMarkings`). Junction stations on a
  deck or in a tunnel (a crosswalk at its end) are not passed yet (lines only).
- [ ] Water: rebuild only the chunks whose cells changed (today any height edit rebuilds the whole map, about
  1.1 s on a worker for Manhattan's 197 x 197 cells); smoother shore edge than `sampleStride` 2 if it shows.
- [ ] Check by hand in the editor: Road `decks` field, Shift-drag of road points, `BridgePier`, `RoadDecks` and
  `WaterBody` inspectors (edits apply, undo, save round-trip).
- [ ] Phase 4, tunnels: profile roads (bridges_plan.md "Profile roads", 2026-12-10) replace the authored
  stretches and the bore. Done: `Road.profileHeights` classifies a road's stretches from its heights against
  the seed ground (deck, open cut, covered) at publish; `RoadTunnels` lines several roofs per stretch, walls
  following the ground, headwalls to the ground, and cuts the open parts' ground exactly (stitched, drawn and
  collided; `NearCutSource::Tunnels`); placed objects in a cut are hidden (`TerrainObjectLayer::SetHiddenAreas`),
  kit items of other roads stay out, a tunnel's own kit only has traffic; roads crossing an open cut get a
  derived slab deck (headroom 4.3 m) or a gap (`TerrainTrailNetwork::DeriveCutCrossings`); `--debug-roads`
  (GameBackendCapture) / `ENGINE_DEBUG_ROADS=1` draws the paths coloured by stretch; the test tunnel and the
  city tubes are profile roads with no bore (`tools/apocalypse_tunnels.py`: joined approaches, up to 10 %,
  deeper under buildings' foundations). RoadSystemTests `TestProfileRoads`, `TestCutCrossings`,
  `TestHiddenObjects`. Open:
  - check every city entrance and a drive through each tube (captures, RTX 4090);
  - Brooklyn-Battery's Manhattan portal: its ventilation building stands too near the street end for the
    tube to pass under its foundation (5-7 m short; the tool reports it); and the dry basins painted as river
    bed at both its ends;
  - detail stamps: roads, portals and walkways asking the terrain for finer ground near the camera (cells with
    a stamp drawing their own detail chunks instead of the 2 m quadtree leaves; seams with the leaves round);
  - a terrain height edit under a profile road reclassifies it only on its next edit (the field's revision
    is not in its signature: it changes as cells stream and rebuilt the whole network while the city loaded);
  - a round tube visible inside where the setting drops ceiling panels; fixtures (exit signs, fire cabinets,
    phones, louvres); cross passages and vent-building stairs; dark and blocked entrances as properties;
  - engine bug: a scene read from disk never restores its `TerrainManager` lists (`cellDataGeneration="0"`
    reads back as a number); a fix and test exist in `.local/tunnels/session_files` (restores only cells this
    process wrote), not applied;
  - check by hand in the editor: `profileHeights` and its settings, dragging a tube point (cut and portal
    move), the `RoadTunnels` inspector, gaps and derived decks.
- [ ] Phase 5, Manhattan's bridges one type at a time (landings joined to the city and the outskirts roads,
  real deck heights, piers, structure; landmark towers in Blender with the user's go-ahead). Each type's kit
  includes its maintenance access as objects and meshes (cable handropes and stanchions, tower ladders and
  hatches, saddle platforms, under-deck catwalks and travellers, edge walkways, pier ladders; bridges_plan.md
  "Decisions", 2026-12-11), with walkable colliders but no climbing mechanic.
  Started 2026-12-11 with Brooklyn: dimensions from the HAER NY-18 sheet and references in
  `.local/reference-images/bridges/brooklyn/`; `BridgeCable` (one object per cable and span: parabolic main
  cable with bands, suspenders, diagonal stays, handropes on stanchions; RoadSystemTests `TestBridgeCable`) in
  `Scenes/Apocalypse/bridge_cable_test.scene` (`tools/bridge_cable_test_scene.py`, placeholder towers, deck and
  anchorages). Next: the Brooklyn tower in Blender (check the Sketchfab candidates in its `sources.md` first),
  the anchorages, the stiffening trusses and promenade, then the city's deck at the real landings.
  2026-12-11: all eighteen water sections laid shore to shore (`tools/apocalypse_bridges.py`, bridges_plan.md
  "The crossings laid"): profile roads ending at the water's edge and joined to the network at all 36 ends, generic
  steel towers, trusses, cables, piers, the Brooklyn tower modelled in Blender. Next: the user's go-ahead on the
  Brooklyn tower before the other landmark towers; the RFK island hub; Jerome Avenue and E 161st Street for Macombs
  Dam's Bronx end; real deck heights and sags from sources; Brooklyn's promenade.
- [ ] Phase 6, the outskirts' crossings, far views, setting state, perf pass.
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
