# Apocalypse setting: plan and notes

The abandoned-city setting (DayZ-like survival in an overgrown, ruined Manhattan), built on the kit city
(`Scenes/City/manhattan_kits.scene`). Started 2026-12-03. Open work is in `todo.md` ("Setting: abandoned
city"); this file holds the plan, the decisions and how the content is organised.

Look targets: `.local/reference-images/apocalypse/` (overgrown avenue with yellow taxis, dusty ruined street,
overgrown towers, empty weedy avenue, sepia collapse).

## Decisions (user, 2026-12-03)

| Question | Decision |
|---|---|
| Vehicles | Found models and scans under CC Attribution (credits kept in `.md/ATTRIBUTION.md`), cleaned up and given detail levels in Blender; own versions against them later if wanted (user, 2026-12-03, after the generated set and a hand-built Blender taxi both fell short); not interactable for now |
| Decals | A decal feature in the engine |
| Props along streets | Extend RoadKit so its items can be prefabs, and set the city's roads up with it |
| Building decay | The setting gets its own kits (duplicated from the city's), not a scene-wide switch |
| Kits | The kit pieces are to be modelled (Blender, against reference photos, or found scanned pieces), not generated, on the same bay grid and piece names so the assembler keeps working; plain wall fill, roofs, floors and far boxes stay generated. Brick tenement first, shown assembled for a go-ahead (user, 2026-12-04) |
| Street models | NYC outdoor models: found first, modelled where none exist; placed from real map data where the city publishes it, plausible fill elsewhere; exact positions not needed (user, 2026-12-04). Enough vehicles for now |
| Terrain | The setting's scene has its own terrain copy |
| Organisation | The setting's assets are kept apart from the base city's |

## Where things are

Everything of the setting lives under `Engine/Core/Assets/Apocalypse/`, scenes under `Scenes/Apocalypse/`.
The base city (`Assets/City`, `Assets/Buildings`, `Assets/Roads`, `Scenes/City`) is read, never written.

```
Assets/Apocalypse/
  Props/      Meshes, Textures, Materials, Prefabs, ATTRIBUTION.md   scanned street props
  Vehicles/   Meshes, Materials, Prefabs                             generated vehicles
  Textures/PBR/<set>/                                                shared texture sets (ambientCG CC0)
  Terrain/Test/                                                      the test scene's archives
  Terrain/Manhattan/                                                 the city's own heights, paint, objects, cell data
  Kits/       (phase 3)  the ruined facade kits and their materials
  Roads/      (phase 2)  the setting's road kit (road_kit.json)
  Decals/     (phase 1)  decal textures, materials and prefabs
Scenes/Apocalypse/
  apocalypse_test.scene        inspection scene: lineups, a dressed street, a camera per case
  manhattan_apocalypse.scene   the city under the setting
```

| Tool | Writes |
|---|---|
| `tools/apocalypse_props.py` | `Apocalypse/Props` (Poly Haven scans, three levels, KTX2, colliders) |
| `tools/apocalypse_vehicles.py` | `Apocalypse/Vehicles` (lofted bodies, three generated levels, paint and burnt variants) |
| `tools/apocalypse_test_scene.py` | the test scene and its terrain; holds `ENVIRONMENT` (the setting's atmosphere) |
| `tools/build_apocalypse_city.py` | the city scene and its terrain copy (`--refresh` copies the kit city's archives again) |

Captures: `sh .local/apocalypse/shot.sh <tag> "<view>"...` (test scene, half-size PNGs in `.local/apocalypse/`),
`shot_city.sh` with `SCENE=` for the city's viewpoints.

New content is checked in the test scene first (a lineup row and a place in the vignette), then goes into
the city.

## Plan

Phases in order; each ends with the feature shown in the test scene, then in the city. Engine work follows
the editor-first rule (`AGENTS.md`): every result is saved scene data with inspector properties.

### Phase 0: first content (done 2026-12-03)

26 scanned props, 22 vehicle prefabs (taxi, sedan, compact, SUV, van, pickup, bus; paints and burnt shells),
the test scene, the city scene with the setting's atmosphere, road wear 0.6 and its own terrain copy.

### Phase 1: decals (engine)

What it is for: cracks, oil and water stains, scorch marks, blood, leaf litter, rubbish and graffiti, on
roads, sidewalks and facades. The engine has none today (road markings are drawn by the road surface
material). Design: mesh decals (user go-ahead 2026-12-03). The plan below is from reading the renderer
(2026-12-03, nothing built yet); file and line references are in the session's plan report.

**What the code already gives.** Blended materials draw after every opaque, depth-tested without depth
writes, are skipped by occlusion, the depth prepass and the terrain virtual texture, and are fogged
correctly: most of what a decal needs.

**What is missing or in the way.**
- Blended materials are not batched (`SceneInstanceBatching::Prepare` skips them), and shared prefab parts
  in a running scene have no placements on the ordinary path: a blended part placed by a RoadKit or a
  terrain layer most likely draws nothing in Play. To check with `ENGINE_DRAW_DUMP`: the clear building
  glass and the vehicles' dusty glass are probably missing in Play for the same reason.
- No backend has a rasterizer depth bias (the pipeline builder has no setter).
- The material flag float is full; free bits are in the per-draw flags (bits 1-18).
- `conformToGround` fits one plane per placement: it does not drape over a curb.
- A blended material casts shadows by default.

**Decisions taken as recommended (say if any should differ).**
1. Decal settings live on the Material ("Material | Decal": decal, depth offset, offset per metre, fade
   start, fade end), so they reach RoadKit and layer decals, which carry only mesh and material; the
   `Decal` component holds placement and geometry.
2. Depth bias as a vertex-shader pull toward the camera along the view ray: the same on DX12, DX11 and
   Vulkan, no new pipelines. Slight bleed over thin occluders at long range, bounded by the fade.
3. Blended batching is opened for decal draws only at first; glass through shared parts is checked and
   fixed separately.
4. Atlas tiles as one small quad mesh per tile with its UVs baked in (instance records have no spare
   lane for a UV rectangle).
5. Instanced decals lie on the local ground plane; only hand-placed decals drape per vertex.
6. Default fade 45-60 m on terrain (under the terrain's first level switch); road decals longer per
   material.

**Built (2026-12-10).** `Engine/Core/Components/Decals/Decal.h`: a mesh decal, as planned (runtime child
mesh, rebuilt on settings, transform or material change, not saved). It differs from the plan in two places:
the image, tint and opacity are on the `Decal` (its material is made from them, alpha blended, no shadows,
double-sided; an own `Material` on the object replaces it), and decals drape from the first version. They
clip the triangles of every mesh in their box (plain, instanced, shared prefab blocks), and terrain from a
height grid (`TryGetHeightAtWorldPosition`, `terrainSpacing`), onto faces within `maximumAngle` of +Z. The
image spans X and Y, projected along Z; seen from +Z the image's right is local -X (left-handed space). An
empty or partial build is retried every 2 s for 30 s (terrain and blocks streaming in).
Editor: `SceneDecalTool` (Scene View, "Paint decals" button or G). It holds a brush: image, size (keep
aspect), turn and turn jitter, tint, opacity, depth and offset. A click on a wall, prop or ground
(`ScenePlacementAndPicking::FindSurfaceHit`) adds a Decal object under a "Decals" group; each placement is
one undo step. Tests: `.local/tests/DecalTests.cpp` (clipping, facing, corner fold, UV orientation, saved
settings). Checked in captures (`.local/decals/test`, Vulkan): a wall decal and ground decals 1 cm up. In
road_test the ground decals show only with far terrain off: road.md "Distant terrain over the carved roads".
No depth pull yet, so the `surfaceOffset` (1 cm default) is the only bias; coarse terrain levels far off may
cover ground decals.

**Milestones.**
1. One decal quad on a wall and on the ground, right in every pass: the Material's decal properties; the
   record lane (`pmxEdgeColor`) and a draw flag; shadows forced off; `Object.hlsl` vertex offset and
   per-pixel distance fade; the `Decal` component (flat quad, runtime child mesh, as `SplineGeometry`);
   tests in `.local/tests/DecalTests.cpp`; editor check on all three backends.
2. Decal draws allowed into instance batches.
3. `tools/apocalypse_decals.py` (atlas, material, tile meshes, prefabs); RoadKit items for decals (a
   `conform` flag, scale jitter); terrain layers (expected to work after 2).
4. Draping for hand-placed ground decals (grid over the terrain field, rebuilt on a field revision).
5. GPU cull distance from the fade end; editor placement tool (click a surface, R turns, scale handle).

**Risks to measure:** the height error between the terrain field and the drawn chunk mesh (sets the
default offset); decals crossing a curb are cut by the curb mesh; relief-mapped terrain layers can make a
decal appear to slide at grazing angles; a decal batch is unsorted against other blended draws.

### Phase 2: RoadKit items as prefabs, and the setting's road kit (engine + content)

Today a kit item is a bare mesh drawn with the kit's one material, so textured props and vehicles cannot
be items.
- `RoadKitDefinition::Item` gets `prefab` (in place of `mesh`): the item draws the prefab's parts with
  their own materials and detail levels (the same shared prefab parts the building assembler uses), and
  takes its collider. Mesh items keep working.
- New anchors beside `curb` and `building`: `parking` (in the P lane, parallel to the curb) and `lane`
  (in a travel lane, by index), so vehicles stand where cars stand.
- Rows get scatter settings: `chance` (share of slots filled), `jitter` (along and across), `yawJitter`,
  and a list of items to draw from by weight, seeded per road, so a row reads as abandoned traffic and
  not a parade. All inspector properties on the RoadKit.
- `Assets/Apocalypse/Roads/road_kit.json`: the city's street furniture plus vehicles, barriers, rubbish,
  debris and (after phase 1) decal items; junction rule sets with jammed junctions and checkpoints.
- `tools/apocalypse_road_kits.py` gives every road of the setting's scene its rows from the road's class
  (avenue: jammed lanes; side street: parked cars and rubbish; highway: wrecks and barriers), as
  `city_road_kits.py` does for the base city. Hand edits in the editor's road kit tool are kept.
- Dense traffic (2026-12-07): through the rows, not merged meshes (kit vehicles are instanced per type,
  so draws follow the ~20 types, not the car count). `ROWS`: parked 0.35 -> 0.8, abandoned 0.10 -> 0.5;
  roads with sidewalks and 4+ travel lanes (`AVENUE_LANES`, 385 of 3,037 roads) get "Jammed traffic" in
  every lane, bumper to bumper: 6.5 m slots, chance 0.95, jitter along 0.25 m, the abandoned traffic's
  types without the bus and box truck (longest member 5.4 m, Police_Car: at least 0.6 m between bumpers). New RoadKit row property `yaw` (degrees, default 0): lanes whose direction
  is against their side's (one-way roads, `Road.lanes` `>`/`<`) get 180, so a one-way avenue's cars all
  face one way (before, the left half faced oncoming). Expected vehicles in the city (row math, junctions
  estimated): ~90k -> ~297k (parked 72k -> 165k, abandoned 16k -> 46k, jammed 84k, wrecks 1.7k), 20 types.
  Applied to the committed scenes' rows only (the full `build_apocalypse_city.py` run would also re-lay
  the buildings and need a new far mesh bake); the next full run gives the same rows.
- Junctions, wrecks, bare roads, no overlaps (2026-12-10):
  - No overlaps: kit vehicles carry `bounds` (their prefab's box collider); `RoadKit::Layout` keeps a
    footprint grid per road and leaves out a row slot that overlaps one laid out before (single items,
    then rows in order: parked cars before lanes), after one retry without its jitter. Only within one
    road's kit: two roads' rows are kept apart by the junctions' clear zones as before.
  - Scenes (kit `scenes`, `apocalypse_road_kit.SCENES` via `scenes()`): vehicles laid out together, with
    yaw, roll (180 on its roof, 90 on its side) and pitch; a tilted member rests on its box. Crash T-bone,
    head-on, rear-end, pileup, rollover, bus crash, police roadblock, flipped car/wreck, car on its side.
    A scene stands anywhere an item does (rows, groups, items, junction fills): "Abandoned traffic" and
    "Wrecks" draw a few.
  - Junction fill (RoadKit `junction*` properties, inspector "Junction fill"): per junction a chance, then
    by weight a lockup (both roads' lanes queued across each other through the box and crosswalks), a
    column (one road's lanes running through one way; now and then every lane fleeing the same way), a
    car or two stalled mid-turn, or a scene. One road fills a junction: the lowest trail index of those
    meeting there (`JunctionIndex` over `JunctionStations`); kit groups "Junction traffic" and "Junction
    scenes".
  - Density classes per road (`DENSITY`, a CRC of the road's object name): empty 8 %, bare 12 % (a few
    parked cars), sparse 30 %, normal 35 %, packed 15 %; they scale the traffic and parked row chances
    and the junction chance (0.5 for normal). Applied to the committed `manhattan_apocalypse.scene` as
    before (rows rewritten, zero-chance rows dropped: 1,555 of them; 2,069 streets with junction fill).

### Phase 3: the setting's kits (content, some shader work)

Copies of the facade kits under `Assets/Apocalypse/Kits/<Kit>` with their own materials, so decay never
shows in the intact city.
- `tools/building_kit.py` takes an output root and a "ruined" preset: heavier weathering, darker and
  less saturated walls, soot above openings, boarded and broken window variants, missing cornice pieces,
  rust on fire escapes, glass materials with interiors dark (no lit rooms) and a share of panes broken
  (a shader option on the interior glass: needs deciding when reached).
- Overgrowth pieces as overlay modules: ivy sheets and hanging vines (alpha-tested cards, generated),
  roof shrubs and saplings from the woodland assets.
- The setting's object archive (`Apocalypse/Terrain/Manhattan/world.objects`) is rewritten to place the
  setting's kit modules in place of the city's (`tools/city_kit_test.py` with the new root).
- Damage states from the building records (collapsed tops, burnt floors) come after, with rubble piles.

### Remodelling in Blender (proposal, 2026-12-03; order to confirm)

The city's models are blockout quality today (generated, vertex-coloured). Remodel in Blender what the
player sees up close and what is not parametric; keep generated what is a system. In this order, each
set starting with one model shown in the test scene for a go-ahead:

| Order | Set | Today | In Blender |
|---|---|---|---|
| 1 | Vehicles (7 types) | generated stand-ins | real-vehicle bodies, interiors, see-through glass, wrecked variants |
| 2 | Street furniture (road kit: street light, traffic signal, signs, hydrant, litter basket; later bus shelter, subway entrance, newsstand, mailbox, phone booth) | boxes and prisms on one material | NYC-pattern pieces with textures; the scanned props fill the rest |
| 3 | Facade kit detail pieces (doors, window frames and sashes, cornices and brackets, stoops and railings, fire escapes, shopfronts, roll-down gates, awnings) | generated modules | modelled modules on the same bay grid, replacing the generated ones by name (the kits already allow it); the setting's ruined variants are made from these (phase 3) |
| 4 | Roof props and interior furniture (water tanks, bulkheads, AC units; floor kit props) | boxes | modelled, the scanned furniture where it fits |
| 5 | Landmarks (the 90 special buildings) | extruded footprints | hero models, a few at a time |

Stay generated: wall and blind modules, the assembler's roofs and floors, blockout boxes and far forms,
road surfaces and curbs, terrain.

### Phase 4: ground and overgrowth (content, the setting's terrain copy)

- Paint: lushness raised along curbs, in tree pits, plazas and parks; grass allowed onto chosen roads
  (`growOnStamps`); the gravel layer as rubble in collapse zones.
- Cracked asphalt and broken concrete materials for the paved layers (the setting's own terrain
  materials).
- Street trees overgrown, dead trees and stumps from the census; saplings through paving.
- Flooded low ground from the DEM (later).
- Outskirts (2026-12-10, `tools/apocalypse_outskirts.py`, also run by `build_apocalypse_city.py`): the land
  off the island (not river bed, not `city_parks.island_mask`, 150 m clear of the city's roads: 472 km2)
  gets no buildings. A shore belt (within 3 km of the city, 121.5 km2) is placed forest; beyond it the
  land is paint only (forest floor) until the far canopy is turned on (`farCanopyDistance` is 0).
  - Paint (outer vertices only, river bed share kept): forest floor grass 0.55 +- 0.2 with soil, plains
    0.95 grass, lushness >= 0.7.
  - Plains: 7 open grass plains (4 in the belt), 320-850 m across, on flat land (< 4 deg); meadow patches
    and lone trees.
  - Placements (archive layers "Outskirts forest", "Outskirts undergrowth", "Outskirts meadow"): 535k
    trees (broadleaf, conifers on the 35-70 m heights, edge trees), 233k undergrowth (bushes, logs,
    rocks), 63k meadow patches; trees off > 38 deg slopes and 4 m clear of road edges. Written by the
    script as ordinary placements (as the overgrowth is), editable with the placement brush.
  - Roads: OSM motorway/trunk/primary only (cache `.local/apocalypse/outskirts/osm_roads.json`), tunnels
    and long or over-water bridges dropped, clipped to outer land, joined by name, runs under 150 m
    dropped: 1,419 roads, 653 km, group "Outskirts roads" (no curbs, wear 0.95, kit traffic only:
    empty 55 %, sparse 35 %, some 10 %). `apocalypse_overgrowth.roads()` skips that group, so the
    overgrowth and the city-road clearance see the 3,037 city roads only.
  - `--refresh` refetches OSM, `--dry` prints the stats only. Bridges into the city: `bridges_plan.md`.

### Phase 5: atmosphere and tuning

Tune `ENVIRONMENT` against the look targets (dust haze, overcast, warm low sun; a second preset for the
clear overgrown look); performance pass on the 3 km Midtown loop with the setting's content (target 80 fps
while moving).

## Notes

- **Sets added 2026-12-04:** `Street` (NYC street models, placed from map data), `Ruins` (rubble and broken
  building pieces, example set pieces) and `Interiors` (furniture and fixtures by building use). Each has
  its tool (`tools/apocalypse_<set>.py`), a `pieces.json` (sizes, categories, placement) and its own
  ATTRIBUTION.md beside the assets. All three are shown in the test scene (`SET_ROWS`, `interior_rooms`).
- **Ruin rule (2026-12-04):** `tools/apocalypse_ruin_rule.py`, settings in
  `Assets/Apocalypse/Ruins/ruin_rule.json` (each parameter documented in its `_doc`). Only the kit buildings
  (city_kit_test's non-hero lots) take part; landmarks and kept buildings never. Score = weight x quantile of
  seeded fractal gradient noise at the lot (districts, `noise.scale` m) + (1 - weight) x hash(seed, BIN);
  the top `shares` become Collapsed / Partly collapsed / Damaged (capped by `max_share`; exclusions on
  floors, glass kits and `keep_intact` viewpoint radii move a building to a lighter state). It runs through
  two optional hooks in `city_kit_test.py` (`FLOORS_HOOK`: fewer floors or 0 to leave a building out;
  `MODULES_HOOK`: drop cornice/roof props), writes the setting's own `world.buildings` (the city's
  assembled buildings, which are what the loaded cells draw, minus the collapsed, partly collapsed
  ones with fewer floors) and points the scene at it, lays pieces into the archive's "Ruins" and "Ruin
  debris" layers and adds two viewpoints ("Ruins collapsed view", "Ruins partly collapsed view").
  `--no-ruins` on the city build skips it. Editor-first gap: the states live only in the build's
  output; the records already carry a `damage` field (build_city_blockout.DAMAGE_STATES) meant for this.
  Captures: near prefab layers (ruins, bushes, ivy, street furniture) were not drawn with
  `nearObjectBlockCells="2"` within the default warmup; with `"1"` and `--warmup 1500` the ruin heaps
  appear (their LOD0 meshes are up to 30 MB per part and stream in slowly).
- **Interiors in the buildings (2026-12-04):** every kit building can be furnished on every floor
  (`BuildingAssembly.interior` = 3, Modular). Pieces:
  - Floor kits `Assets/Apocalypse/Interiors/FloorKits/<use>/floorkit.json` (15: Apartments, Offices,
    OpenOffice, Clinic, Lobby and ten shop kinds), written by `tools/apocalypse_interiors.py --kits` from
    the interior prefabs: props with their own parts and materials (`parts`, lodDistances from
    `tools/lod_policy.py`), the interior door frame (`Pieces/door_frame.mesh`), `doorLeaf` (prefab, hinge,
    swing), `damage` shares for ruin 1 and 2 and the debris props. The six kits' `kit.json` `floorKits`
    point at them (`FLOOR_KITS` in `tools/apocalypse_kit_tenement.py`); clear glass is the kit's
    `glass_<tone>_clear.material` where a floor is furnished.
  - Interior doors: three leaves modelled in Blender (`tools/blender/kit_doors.py`: four-panel cream and
    brown, flush oak; `Interiors/Doors`, `--doors`).
  - Doors are objects: kit doors and interior doors spawn as children with a `Door` component
    (`Engine/Core/Components/Buildings/Door.h`: open 0..1, swing, lift for roll gates). Their state is the
    building's: `BuildingAssembly.doorStates` (key -> open, saved, edited in the inspector's "Doors" list or
    on the door object), else a seeded share open (`doorOpenShare`, `ruinDoorOpenShare`). Interior leaves are
    objects within `colliderDistance` (and always in the editor), instanced beyond.
  - Ruins: ruin 1 (damaged) and 2 (partly collapsed) wreck each floor (`WreckFloor` in
    BuildingAssembler.cpp): props removed, tipped over (face down or on a side) or shifted, partitions
    removed, door leaves gone, debris scattered (role `interior.debris.*`, no colliders). Ruin 3: nothing.
  - A raised first floor (brownstone stoop) gets a landing and inner steps from the entrance down to the
    hall (`interior.landing`).
  - The city: `tools/apocalypse_interior_rule.py` sets interior 3 and the floor kits per building in the
    setting's `world.buildings` (kept use from the city assembly; shop kind by kit and seed; 8 % of office
    floors clinics); `apocalypse_ruin_rule.building_archive()` calls it on each rebuild.
  - Test scene: `tools/apocalypse_interior_scene.py` -> `Scenes/Apocalypse/interiors_test.scene` (one
    building per kit plus the tenement damaged and partly collapsed; views "<name> street/hall/floor
    2/window/room").
  - Surfaces (2026-12-11): `tools/apocalypse_interior_surfaces.py` (run before `apocalypse_interiors.py`)
    makes aged ambientCG floor, wall, ceiling, trim and core materials (`Interiors/Surfaces`, world-tiled,
    dim: the power is off), a ceiling piece (`Pieces/ceiling_tri.mesh`) and room-side wall linings for the
    masonry kits (`Interiors/Linings/<Kit>`, kit.json `innerParts`); each floor kit names its set in
    floorkit.json `surfaces`. Checked in `interiors_test.scene` (Tenement room, Brownstone hall, Glass
    modernist floor 2; RTX A2000 Laptop dev PC). Interior door frames use `door_trim_interior.material`.
  Open: the four-panel door leaves are a harsh high-contrast white up close (the frame is fixed); the stair core is stretched on tall ground floors (the terrain under
  it is gone since the buildings stand on their base course, 2026-12-05); no floor holes for ruins (debris only); Door edits on a spawned door
  do not go through the editor's undo; no reference photos were collected for the interior doors.
  Streaming (user, 2026-12-04): rooms, partitions, landings, stairs and doors are always built; only the
  furnishings (`interior.prop.*`, `interior.debris.*` and their colliders) wait for `interiorDistance`
  (1000 m for now). Structure casts sun shadows, furnishings do not. A building with an interior gets no
  solid shadow proxy (it sat 0.5 m inside the walls and lit only a strip along walls and ceilings), so
  sunlight comes in through the windows.
- **Nothing grows in the roadbed (user, 2026-12-07):** trees belong on sidewalks only, and weed patches
  in the parking and travel lanes grew up through the road kit's parked and abandoned cars (which the
  engine lays at slots of its own, so the overgrowth cannot dodge them one by one).
  `apocalypse_overgrowth` now lays trees and weeds from the curb outward only (weeds 0.3 m past it) and
  drops any tree, bush or weed inside any road's bed (`RoadBeds`: side streets crossing an avenue, the
  inside of bends): 110,823 left out, 82,449 trees / 229,234 bushes / 635,729 weeds remain.
- **Overgrowth on the ground (2026-12-08):** trees, bushes and weeds stand on the terrain under each
  (`settle()` in `apocalypse_overgrowth`, from the height archive; `--settle` redoes only that on the
  archive as it is, keeping editor edits). Heights taken along the road's centre line floated half of them
  more than 0.3 m (up to 27 m): the road's points meet the terrain only at themselves, and sidewalks are
  terrain. Check a view with `python tools/ground_gap_overlay.py <capture run folder>` (rings and dotted
  lines from each root to the terrain; needs a capture from 2026-12-08 on, which records the camera).
- **Things inside the assembled buildings (2026-12-04):** overgrowth, ivy and roof furniture were
  laid out for the city's blockout boxes and kit-test buildings, so bushes, weeds and trees grew
  inside the assembled buildings (about 15,000, through floors and windows), ivy hung on walls that
  are not there, and roof units sank into top floors or floated. `tools/apocalypse_footprints.py`
  reads the assembled buildings' tiers (outline, floor heights from the kit; collapsed ones left
  out): `apocalypse_overgrowth` leaves out plants inside them (38,773) and hangs ivy on their own
  street walls (ivy 68,534 -> 210,036 pieces: every assembled building now gets it, not only the old
  boxes'), and `apocalypse_ruin_rule.seat_roof_items` moves roof furniture onto the roof of the
  highest tier over it. Left: the 8,364 old "Buildings" boxes with no assembled building (kiosks,
  the Times Square booths) still draw as boxes.
- **Kit-test towers (2026-12-04):** `apocalypse_ruin_rule.drop_assembled_kit_modules` removes the old "Kit
  buildings" layer pieces inside assembled building footprints (they drew a second facade). 162,828
  dropped; 243,835 remain, towers with no assembled building yet, which need assembled buildings later.
- **Buildings on the ground (2026-12-05):** the ground inside a Manhattan footprint rises above the
  building's base (its record's y, the lowest ground along its outline) by 1.2 m in the median and 5.5 m at
  the 99th percentile, so the terrain covered ground floors. Cutting the terrain under each building was
  tried and taken out again (user): the terrain stays as authored, and the buildings are raised instead.
  `tools/apocalypse_ground_rule.py` (called by `apocalypse_ruin_rule.building_archive()` on every
  rebuild; standalone it updates the archive in place and is idempotent):
  - each building's y goes to the highest ground inside its footprint plus 2 cm (collapsed ones stay);
  - it stands on a concrete base course: kit.json `plinth` (`BuildingKitDefinition::Plinth`: the unit box
    `Kits/Modules/plinth_box.mesh` with `Kits/Materials/plinth_concrete.material`, 6 cm proud of the
    wall, 1.5 m deep), laid under each outside wall by the assembler. Where the ground falls further,
    `BuildingAssembly.foundation` takes it down to the lowest ground along the walls and 1 m out from
    them, plus 0.3 m buried (21,730 buildings; median 2.4 m, up to 27.5 m at the waterfront, where it
    stands as a retaining wall);
  - an entrance above the street gets concrete steps (`BuildingAssembly.entranceDrop`: floor over the
    lowest ground 1 m out from the front; 30,669 buildings): a block under the entrance module's own
    steps (kit.json plinth `stoop`: their span along the bay and reach, measured from the trim mesh), then
    18 cm risers on 28 cm treads out to the street. Deeper than 3 m (`MAX_STEPS`, 460 buildings) the door
    opens over the base with no steps;
  - both are inspector properties ("Building"), so a building can be set by hand.
  What sits on the buildings follows them: `seat_roof_items` seats roof furniture on the raised roofs,
  `raise_ruin_pieces` lifts the ruin pieces on a raised building by its raise (from the buildings'
  `RAISED`), and ivy is laid out from the setting's raised archive. The data in place was settled once
  on 2026-12-05 (17,289 roof items, 604 ruin pieces, ivy laid out again). Interiors, stair cores and
  doors are the assembler's and move with the building. Checked 2026-12-05 by capture: a Brownstone
  stoop (steps down to the sidewalk), a 25 m cliffside base in upper Manhattan (grounded), the stair
  core hall (no terrain).
  Later the same day: the base course runs under party walls too (a party wall stood over open ground
  where the neighbour was raised less or the lot beside is open; seen beside the Park Avenue
  viaduct, which turned out to be painted terrain, not a road deck), and a foundation deeper than a
  storey plus the kit's plinth depth carries basement storeys on a masonry kit's outside walls
  (`basement.window`: its floor windows, floors -1, -2 ..., fake-room glass since nothing is behind
  them), the plinth under them; the glass kits keep the plain base. The cliffside tenements read as
  hillside buildings now. BuildingAssemblyTests `TestBaseCourse`.
- **Seated instead of raised (2026-12-11, user: remove the foundations; stamp the outline into the
  terrain and extrude it down):** `ground_settings` now seats every standing building
  (.md/buildings_notes.md "Seated buildings"): sunk to the lowest ground along its outline, no base
  course (`baseCourse` false, so no basement storeys either), the terrain cut along the outline at
  its own height (`groundFollow`, `groundBand` 0.25) and dug out 0.3 m under the ground floor
  (`groundDepth`); entrance steps only where the street in front still lies lower (844). Leaning
  and toppled buildings keep the raised rule (`ground_settings(..., seated=False)`, 641). Tried
  first on `Scenes/Apocalypse/building_ground_test.scene`. Applied in place on 2026-12-11
  (`python tools/apocalypse_ground_rule.py`, then the alleys again): 42,463 buildings moved down,
  median 1.36 m, up to 27.2 m at the waterfront; `settle_objects` moved 25,368 roof items onto the
  lower roofs, 222,756 ruin pieces and ivy sheets with their buildings, and fitted 72,197 stand-in
  boxes; then `ivy_on_ground` put the 70,620 ground ivy sheets (pieces.json attach "ground") on the
  terrain at their wall (the lowest ground across the sheet: following the building left them
  mid-wall on the uphill side or underground). Far meshes rebaked (BuildingFarMeshBake --shell, 3,067
  cells; stale cell files removed). Captured (Vulkan, RTX A2000 Laptop 4 GB, 1280x720, with
  ENGINE_FAR_BUILDINGS_DISTANT=0: the full run hit the known out-of-memory, engine_notes "Video
  memory"): median, 4 m and waterfront buildings meet the ground with no gap or concrete; ivy starts
  at the ground. The uphill walls now carry the ground: over 4 m on 1,729 buildings, over 10 m on 119
  (waterfront lots, where the raised rule had a retaining wall). Not rerun through the ruin rule:
  its states file (.local/apocalypse/ruin_rule/states.json) was gone, and a rerun would have
  recomputed which buildings are collapsed. Later that day (user): bays the ground covers are plain
  wall (`groundLine`, `groundBlind`; .md/buildings_notes.md "Seated buildings"): 36,562 buildings
  got a ground line (world.buildings 5.7 -> 11.6 MB), far meshes rebaked.
- **Ruined facades and tall ground floors (2026-12-05):** a damaged or partly collapsed masonry
  building loses clusters of upper bays (`BreakOpenings` in BuildingAssembler.cpp, after the assembly;
  the module, its overlays and props on that bay go; `BuildingAssembly.ruinOpenings`, -1: 0.06 damaged,
  0.14 partly collapsed), and a partly collapsed one a ragged top (runs of its top floor's bays, sometimes
  the floor under). Seeded by the building; never the ground floor; glass kits untouched. Each opening has
  jagged wall stubs against the intact bays beside it (kit.json "ruin", `BuildingKitDefinition::Ruin`:
  the ruin set's WallEnd_Brick_L/R copied per kit as `Modules/ruin_end_L/R.mesh` in the colour of the
  kit's walls, drawn on the kit's wall material (triplanar), their inside faces on the set's plaster;
  `apocalypse_kit_tenement.ruin_for`). Kit-specific broken pieces are to come (user). The ivy does not
  know the openings yet. A tall ground floor's stair core climbs in whole
  flights (Brownstone 2 x 2.7 m, glass towers 2 x 3.5 m) instead of one stretched flight; the upper ones
  are `core.flight`, the core without its doorway (`apocalypse_kit_tenement.closed_core`, written beside
  each kit's core_stair.mesh). BuildingAssemblyTests `TestRuinOpenings`, `TestBaseCourse`.
- **Breaches, disarray and tilted buildings (2026-12-10):** toward the reference images (open floors
  behind broken facades, a tower fallen onto another, ransacked rooms), built as routes for players and
  NPCs. All of it is saved building data the editor shows and edits.
  - `BuildingAssembly.breaches` (inspector "Breaches": Face, Column, Floor, Bays wide, Storeys high,
    Depth; `BuildingAssemblySpec::Breach`): `CutBreaches` in BuildingAssembler.cpp, a pass over the
    assembled pieces before `BreakOpenings`. The wall's bays in the range go with what hangs on them;
    behind them the floor slabs above the breach's lowest storey are cut back with a ragged convex ring
    (the top storey's by Depth, less per storey down: stepped ledges with their rooms open), partitions
    are trimmed at the edge, doors and furnishings on the lost floor removed, other walls' bays, end
    strips and corner piers standing in the void cut; reaching the top storey it takes the crown and the
    roof behind. Never cut: the stair core (the cut stops 0.7 m short of it) and the lowest storey's
    floor, so a breach from Floor 0 is a way in off the street. Where a ledge is at least the storey's
    rise / tan 36 deg + 0.3 m long, a fallen slab leans from the upper floor's edge down to the ledge
    (`interior.ramp`: walkable, in the collider; its foot and its head are kept clear of partitions and
    furniture), a second way between storeys; a two-storey ground breach needs Depth >= ground height /
    0.727 + 0.3 (tenement 5.3 m). Other cut edges sag by chance (`interior.sag`). Masonry kits get their
    jagged stubs (`ruin.edge`) beside the opening, slabs a dark edge strip (`interior.floor.edge`). A
    tower's bays are its blocks (4 storeys), so its breaches are at least a block high. Far meshes follow
    (the record hash includes the breaches); a far shell shows a breach as a recess onto its backing prism.
    BuildingAssemblyTests `TestBreaches`.
  - `BuildingAssembly.disarray` (0..1, "Interior"): scales the floor kit's new damage level
    `damage.abandoned` (furniture gone, tipped or shoved, doors off) and strews `damage.litter` (paper,
    boxes, cans, suitcases; `tools/apocalypse_interiors.py` `DAMAGE`, `LITTER`); a ruined building takes
    the worse of that and its ruin's level per share. Not part of the far mesh hash.
  - A building archive record has optional `pitch` and `roll` (`BuildingArchive::Record::Matrix`; the
    building object's rotation x and z in the editor, kept by Collect/RestoreCellBuildings and the far
    meshes): a building tipped about its front's base edge.
- **City-wide ruin pass (2026-12-11):** `tools/apocalypse_ruin_rule.py` now plans breaches
  (`plan_breaches`, rule "breaches"), picks heaps and loose debris by the kit's material family (rule
  "materials"), tilts buildings (`tilt_buildings`, rules "toppled" and "leaning": the record's `pitch`)
  and clears what stood on ruined walls (`clear_ruined_walls`). Run over the city: 10,115 breached
  buildings (12,277 breaches, 5,017 ways in off the street, 2,734 walk-up slabs), 150 toppled and 652
  leaning. Far meshes rebaked (3,067 cells, 221 s, `--force --shell`). Times Square street view 18.4 ms
  median, p95 21.0 ms (RTX 4090, Vulkan, 1280x720; 18.2 ms before the pass). The data before the pass
  is in `.local/apocalypse/backup/2026-12-11_before_ruin_pass/`.
  - Seen in the captures, open: a collapsed lot reads as a small grey heap beside a blank party wall
    (bigger piles in the lot's material, a broken party wall); brownstone wall ends are red brick
    (wall end by family); rooms behind windows and breaches are bright (interiors are to be dark: no
    power); a breach's opening is clean, with little rubble under it.
  - **Rejected (user, 2026-12-11):** a whole building tipped rigidly from its base does not look real
    ("there should be bending, stretching and large chunks taken out"). The 150 toppled records are to
    be replaced by wrecked towers (next item); small leans may stay if they pass a look.
  - Engine fix found by this pass: `BuildingFarMeshes::RunDistant` kept a distant cell pending for ever
    when none of its buildings baked to a mesh (a cell of collapsed lots), merging it again every frame,
    so "far objects settled" never came and captures timed out waiting for residency. Such a cell is
    now marked missing and keeps its boxes. `ENGINE_FAR_OBJECT_LOG=1` also prints the terrain's pending
    far-object cells every 300 frames.
- **Front room (2026-12-11; user: "fences in cars, stairs going out into the road"):** where a lot
  fronts the roadbed, a brownstone's stoop (3.2 m out) and areaway railing (1.8 m) stood in the road
  among the parked cars, and the entrance steps of a raised building ran up to 7.8 m out. Measured
  city-wide: 2,082 of 39,077 street-fronting buildings had steps past the curb, 689 of them the kit's
  own stoop; the street of the "Ruins partly collapsed view" has 0.25-1 m between facade and roadbed.
  - `BuildingAssembly.frontRoom` (inspector "Building"; `BuildingAssemblySpec::frontRoom`): clear ground
    in front of its street walls out to the roadbed (m; 0: not limited). The assembler keeps 0.3 m
    free: with less than the kit's ground bays need (kit.json `frontRoom`: `{"ground": [reach, role],
    "entrance": [reach, role]}`, `BuildingKitDefinition::FrontRoom`) the plain bay and the entrance
    are laid as the kit's flush ones (Brownstone: `ground.shop` for the areaway bays, `ground.service`,
    a door at street level, for the stoop; its inside landing follows that door's sill). The
    entrance steps (`entranceDrop`) go straight out only where the flight ends short of the roadbed;
    else a landing and the flight turned along the facade toward the longer side of the front; with
    under 0.8 m for a landing the door opens over the base. BuildingAssemblyTests `TestFrontRoom`.
  - `tools/apocalypse_ground_rule.py` measures it (`front_room`: the nearest roadbed within 9 m of the
    front, 4 m of the other walls) for every record and writes the kits' `frontRoom` from their
    modules' bounds (`front_room_for`; only the Brownstone has flatter bays to fall back on). Run
    standalone it now leaves tilted records seated (it re-raised the 802 on its first run; restored).
    4,697 buildings have less than 3.5 m in front. Far meshes rebaked (4 min; the far-mesh key
    leaves an unset `frontRoom` out, so adding the property did not invalidate the cache by itself).
  - Open: tenement and loft entrances (0.9 m and 1.2 m out) have no flush fallback: 140 of them stand
    within 1 m of a roadbed. Parked cars are not checked against what stands on the sidewalk.
- **Wrecked towers (2026-12-11, first model, waiting for the user's go-ahead on the set):** whole
  destroyed buildings modelled in Blender, for what the kit assembler cannot do (look targets 6-13 in
  `.local/reference-images/apocalypse/README.md`: towers gutted to slabs and columns, slices torn out
  with slabs hanging off the break, a tower kinked over onto its neighbour). The kit breaches stay the
  city-wide walk-in routes.
  - `tools/blender/wreck.py` builds one from a recipe: the facade from the kit's own bay modules (so
    it matches the standing buildings beside it), each panel kept, kept without glass or gone; a slab
    per storey with ragged breaks where the damage field took it, columns (stumps under lost floors),
    the kit's stair core on every storey; broken slab panels hanging off the breaks by their bars;
    then everything bent about a spine (a lean and kinks spread over a few storeys); piles at the
    foot made of broken floor panels, some stacked, over a bed of smaller pieces. Damage field:
    ellipsoid chunks with a noisy surface, a ragged top, facade stripping by noise. Detail levels are
    built again with less, not decimated. A collision mesh (slabs, columns, stairs, standing facade,
    piles) makes floors and stairs walkable.
  - `tools/apocalypse_wrecks.py` holds the recipes (`WRECKS`), runs Blender, installs meshes and
    prefab under `Assets/Apocalypse/Wrecks` and writes `wrecks.json` (size, triangles, where the bend
    puts the roof and the front face: for fitting a wreck against a neighbour); `--render` renders
    each into `.local/apocalypse/wrecks/renders`. The `.blend` of level 0 is kept in
    `.local/apocalypse/wrecks`. `tools/apocalypse_wreck_scene.py` writes
    `Scenes/Apocalypse/wrecks_test.scene`: each wreck with a standing tower of its kit across a 24 m
    street, as tall as the wreck's bent face is high there, and nine views per wreck.
  - `Wreck_Precast_Kinked_A` (PrecastFinTower, 40 x 30 m, 30 storeys, kinked 22 degrees at storey 11):
    427,754 / 187,104 / 77,766 triangles, levels at 160 m and 520 m, collision 27,510 triangles, 229 MB
    of meshes (a vertex is 264 bytes; corners that differed only in paint are merged, bars are shaded
    smooth: it was 329 MB). Test scene on the RTX 4090, Vulkan, 1280x720: 2.8 ms median.
  - Open: the set (gutted standing towers, glass and masonry kits; a wreck is tower kits with
    `blockBays` and a rectangle only), vegetation on wrecks (look targets 11-13), placing them in the
    city (by footprint and height within a stretch, a kinked one where its bent face meets a roof
    across the street; the building record removed; a layer drawn far enough for a tower), mesh size
    (keep the set small and reuse it), the clean stair core where the tower is torn open.
- **Fit of the distant boxes (2026-12-05):** about 70 % of the box buildings ended in a part storey
  (windows cut by the roof): the box facades now fit whole storeys to the box height
  (`BoxFacadeMapping`). The assembled buildings' stand-in boxes are fitted to their building's roof
  (`fit_stand_ins`, run after the archive is written), so the roofline no longer jumps when a cell
  loads.
- **Prefab parts and scene objects (audit 2026-12-07, branch city-prefab-merge):** the city's prefabs
  are already "one object, combined mesh": the street models' importer bakes every opaque material of
  a model into one atlas (one `Body` mesh per level), so every street light, signal, sign, hydrant,
  basket, bench, rack, meter, kiosk and roof unit is one object with one Mesh and one Material; none
  carries a Light. Only PhoneBooth_Glass, BusShelter_Glass, StreetLight_Davit (not placed) and the 29
  vehicles keep a second part, their alpha-blended glass, which one Mesh cannot share with the opaque
  body (one Material per Mesh, no submeshes). Neither draw path makes objects per placement: RoadKit
  items (lights, signals, signs, hydrants, baskets, cars) and the archive layers draw through
  `SharedPrefabParts`, one scene object per distinct (geometry, material, level, shadow role) for the
  whole scene, so a prefab's part count costs a few objects city-wide, not per instance (a vehicle type:
  2 parts x 3 levels). RoadKit ignores prefab colliders (kit items do not collide).
  The per-instance objects are the archive layers' streamed colliders: `TerrainObjectLayer::Update`
  makes one "Prefab collider" object (PrimitiveObjectCollider + RigidBody) per collider per placement in
  the 3 x 3 cells round the camera and keeps them disabled out to 3 cells. Offline on the Midtown loop
  (world.objects, 128 m cells, the loop's 96 points): ~590 enabled and ~580 disabled collider objects on
  average (max 883 / 1,120), 5,900 made over a lap; sidewalk sheds 39 %, roof units and water tanks
  20 %, assembled-building boxes 11 %, bike racks, meters and baskets most of the rest. City-wide
  167k placements carry a collider. The lever is there, not in the meshes (todo.md "Setting: abandoned
  city", item "Combined prefabs"). Glass made opaque and baked into the body atlas would drop ~3 shared
  objects per vehicle or booth type (~95 city-wide) at the cost of see-through windows.
- **Vehicles, next (2026-12-03):** the generated set (`tools/apocalypse_vehicles.py`) is a stand-in. Each
  vehicle is to be modelled in Blender by script (.claude/rules/modelling-assets.md): the taxi first, shown in the
  test scene for the user's go-ahead, then the others; the road kit's items are swapped as they land.
- **Vehicles, stand-ins (2026-12-03):** no realistic CC0 vehicle models with usable licences were found (the free
  realistic ones are marketplace assets with their own licences; the CC0 packs are stylised low-poly), so
  they are generated. Paint is one chipped-paint texture tinted by the material's base colour; the chip
  pattern's size is `PAINT_REPEAT`. Bodies are faceted up close; they are made for street distance.
- **Props (2026-12-03):** PropCook cannot reduce hard-surface models made of many UV islands, so far
  levels of those are vertex-clustered (`cluster_level`).
- **Test scene:** `Road.sidewalkLayer` did not paint the street's W lanes there (painted in the archive
  instead); not looked into.
- **Measured:** the city scene's Times Square street view, 1080p capture: 14.2 ms median (no setting
  content placed in the city yet).
