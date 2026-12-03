# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

## City scene: Manhattan (branch `city-scene`)

Goal: a good base city first: a playable Manhattan, intact and as it stands today, built from open survey data
rather than modelled by hand. It starts as a blockout and is then dressed: ground, streets, buildings with
facades, street furniture, LOD that holds up from street level to the skyline. The data gives the layout and
scale. The destruction and post-apocalyptic theming (ruin, overgrowth, flooding, haze) comes later, authored on
top of the finished base: see "Later: the setting" at the end. Base work keeps the hooks it needs (a damage state
per building record, road wear, a spare paint layer) but does not build it.

### Base city: next, in order (2026-12-01)

1. **Roads finished** ("Road system" below): the curb leftovers; junction surfaces (the ground inside curb
   corners and in a Y's gore is not roadbed yet: phase 4 fills and grades it); paint at merged junctions
   (done 2026-12-01); markings on far tiles; far roads fading at grazing angles (done 2026-12-01); road wear
   for an intact city (0.35 to 0.1, done 2026-12-01); city highways without curbs (run `city_streets.py
   --roads-only` where the caches are); phases 4-6.
2. **Ground:** paved plazas painted as such (Parks feature codes); textures for asphalt and concrete (plain
   colours today); street-level clutter in the footprint data (kiosks, subway entrances standing in Times Square
   streets); Hudson Yards' rail yard pit; load and frame cost of the roads measured.
   - Map edge (done 2026-12-01): the terrain ends flat at the map's outer edge (cells -h..h), no skirt wall
     and nothing past it. Distant nodes over the edge split until it falls on their grid lines and mesh only
     their part inside; nodes outside are not drawn (the extra cell column past -h is gone too).
   - Watertight terrain seams (done 2026-12-01): no skirts. The distant quadtree is balanced 2:1 on sides
     and corners; each node is meshed with its eight neighbours' sizes (TerrainManager::FarSeams, hashed into
     its key, so a node whose neighbours change is built again), every edge between two nodes meshed once by
     the finer from vertices both compute alike: a node of its size from the same samples, a coarser one from
     the parent's volume built that node's way (SurfaceNetsSeams::coarser). Morph targets are a function of
     level and position; cells shared with a finer node do not morph, an equal neighbour's cells morph with
     its distance; distant tiles use the near leaves' morph curve. Crack check (Coverage render mode, sky
     pixels between terrain; mountains of the landscape archive, 1.2 km flight, 31 frames): 2,999 px with
     `ENGINE_FAR_SEAMS=0` (nodes on their own, the old open faces), 5 px seamed. Loaded cells are
     collision only while the distant set is shown, so they need no join. Test: TerrainVolumeTests
     CoarseSeam.
3. **Buildings:** the piece plan ("Buildings: pieces, outlines and hollow shells" below; steps 1-4 done
   2026-12-02: kit pieces with thickness, any flat-faced outline, hollow shells, floors and stair core,
   the city's real outlines; next step 5, interiors near the player only), then streaming assembled
   buildings with the cells (5), the other kits (6), landmarks (11). Stage 4 still to check in the engine.
4. **Streetscape:** species-matched street trees; street furniture as instanced layers (street lights, traffic
   lights and signs at junctions, hydrants, benches, bus shelters, subway entrances, newsstands).
5. **Play:** walkable collision, navigation, player start and routes (12).

### Requirements (measured 2026-11-30 from the downloaded data)

**Distances**

| What | Value | Consequence |
|---|---|---|
| Main island | 21.0 x 4.4 km bounding rectangle, long axis ~29 deg east of north; widest 3.8 km; 54.6 km2 | world must be at least 21 km on its long axis |
| Borough incl. Governors, Liberty, Ellis, Randalls, Roosevelt Islands | 36 land parts, 58.8 km2; north-aligned bounds 11.9 x 21.7 km; nothing farther than 12.2 km from the origin | float32 is fine (about 1 mm steps at 12 km); no origin rebasing needed |
| Backdrop shores (NJ across the Hudson ~1.3 km, Brooklyn/Queens across the East River 0.2-1.2 km) | about 15 x 25 km with backdrops | larger than the current 24.2 km terrain map on the long axis: grow the map (E=94 -> ~100) or rotate the world 29 deg to the street grid (then 5.3 x 21 km) |
| Longest sight lines | avenues and the rivers are open for 10-20 km; from the 472 m tallest roof the horizon is ~77 km | far clip >= 25 km (blockout uses 30 km); haze is the design lever that caps cost |
| Ground height | about 0-80 m (Inwood / Washington Heights highest) | fits the terrain's +-2048 m at 1/16 m |

Proposed detail rings (to validate by capture): **0-250 m** full detail (facades, props, colliders);
**250 m-1.5 km** textured blocks with roof features; **1.5-6 km** merged block meshes; **6-25 km** skyline
only (the 2,208 buildings over 60 m), the rest fogged out. The base city needs the far rings to hold up in clear
air; the setting's dust haze (later, ~4-8 km visibility) can only make them cheaper.

**Building counts** (NYC Building Footprints, Manhattan = BBL borough 1)

- **45,171 footprints** (of 1,082,928 citywide): 44,602 buildings, 398 garages, 171 other structures.
- Implemented: 45,033 (dropped 138 under 2 m tall, under 15 m2, or without geometry).
- Roof height: median 17.8 m; 6,814 over 30 m, **2,208 over 60 m**, 499 over 120 m, 88 over 200 m,
  15 over 300 m; maximum 472.4 m.
- Footprints cover 19.3 km2 (a third of the island). Per 128 m terrain cell: 3,121 cells occupied, median
  10 and maximum 95 buildings.
- Blockout geometry (box placements, 2026-11-30): 76,252 stretched boxes for 44,943 buildings (10,474
  footprints split into 2-8 boxes), covering 95.3% of the footprint area with 3.1% spilling outside; 90
  special buildings (88 over 200 m plus the Flatiron Building and Grand Central) as their own meshes. The
  earlier merged version had 33,083 prisms, 723k triangles and 1.31M vertices in 275 tiles of 512 m.

**Engine requirements found**

- Static mesh memory: every mesh vertex is the 264-byte `AnimationVertex`. The merged tiles' 1.31M vertices
  took 341 MiB; the box blockout needs one 20-vertex box and 3.7 MiB of meshes in all. A lean static vertex
  (as `TerrainVertex` does) is still needed before kit facades multiply the geometry.
- Object count: CPU cost is ~2 ms per 1,000 batch objects (landscape notes). Box placements are drawn
  instanced in blocks of up to 4,096 per prefab, so 76k boxes are a few dozen batches (202 scene objects).
- Per-axis placement scale (done 2026-11-30): `TerrainObjectLayer::Placement::stretch` multiplies `scale`
  per prefab axis. Saved as "stretch" in small layers and as "TLP2" packed records (TLP1 when no placement is
  stretched, so other layers save as before), object archive version 3 (version 2 still loads), static
  baking turns unevenly scaled static prefab instances into stretched placements, the placement handle
  edits it when the layer's "Allow stretched placements" is on (off: even scaling, as before). Shading is
  exact for boxes; other meshes' normals lean slightly under an uneven stretch (instances transform normals
  by the placement matrix in Object.hlsl; a cofactor transform would fix it). Regression test:
  `.local/tests/PlacementStretchTests.cpp` (25 checks).
- Streaming (stage 4, 2026-11-30): 71,997 boxes stream with the TerrainManager's cells from its object
  archive; 4,255 (buildings over 60 m) stay in an always-loaded scene layer. Object archive version 4 stores exact positions and yaws for stretched or `exact` layers (version 3
  quantized to 2 mm, 1/16 m and 1.4 degrees). Scene parse and deserialize (no graphics) 1.2 s before and
  after: the 1.9 s scene start was batch preparation, not measured without an engine run.
- Collision (done 2026-11-30): the box prefabs carry a box collider and a static body. The Buildings layer
  streams them (`TerrainObjectLayer::colliderCellSize` 128 m, `colliderCellRadius` 1, both in the
  inspector): while playing, the placements in the game camera's 128 m square and the eight around it have
  collider objects; squares the camera leaves are disabled (their bodies leave the physics world) and
  removed two squares further on. 0 keeps the old behaviour (a collider object per placement). Special
  buildings and the island ground have static mesh colliders. Checked: the explorer driven at a wall 15 m
  away stops at 14.66 m (its 0.35 m capsule); along 1.5 km of the Midtown loop 110-250 collider objects
  exist at a time, frame median 7.05 ms, p99 9.5 ms, none over 33 ms.
- Repository size: city meshes are stored in Git LFS (`Engine/Core/Assets/City/**/*.mesh`).

### Data sources (open, free to use)

| Data | Source | Use |
|---|---|---|
| Building footprints with roof height, ground elevation, year built | NYC Open Data `5zhs-2jue` (Socrata API, GeoJSON) | buildings (used) |
| Shoreline, water-clipped | NYC Open Data Borough Boundaries `gthc-hcne` | island ground (used) |
| Ground elevation | NYC 1 ft DEM from 2017 LiDAR (NYC Open Data); USGS 3DEP 1 m DEM (public domain) | terrain heights |
| LiDAR point clouds | NYC 2017 topobathymetric LiDAR (NYS GIS Clearinghouse); USGS 3DEP | roof shapes, river bed |
| 3D building model (LOD2 roofs, 2014) | NYC DoITT 3D Building Model (CityGML / multipatch) | roof shapes for landmark blocks |
| Roadbed, sidewalks, curbs, parks, plazas, hydrography | NYC Planimetric Database (NYC Open Data) | street and park layout, terrain paint |
| Lot data: land use, floors, building class, year | MapPLUTO (NYC Department of City Planning) | facade style per building |
| Street trees (683,788 citywide) | 2015 Street Tree Census (NYC Open Data) | street trees (used); later overgrowth seeds |
| Roads, bridges, rail, names, POIs | OpenStreetMap (ODbL: attribution and share-alike on the database) | bridges, tunnels, labels |

Not usable: Google Photorealistic 3D Tiles, Apple and Bing 3D (terms forbid extracting geometry).

**Tools.** Python with numpy and shapely 2.1 (installed; footprint, union and triangulation work). pyproj
for exact State Plane (EPSG:2263, feet) conversions if needed; the blockout uses a local tangent plane at
Manhattan's reference point (40.7831 N, 73.9712 W), +x east, +z north, under 0.1% error. GDAL/rasterio
for DEM rasters, PDAL for LiDAR, QGIS to inspect layers, Blender (blosm add-on) for hand-modelled landmarks.

### Stages

- [ ] **2a. Ground follow-ups:**
  - Far tiles appear only once every wanted tile is built (`TerrainManagerFarVolume`: 507 from the Uptown
    aerial, 4 at a time, about 27 a second), so the distant ground pops in 20-50 s after start, in the landscape
    too; nothing caches them on disk (the old `.fartile` cache is gone). Captures need `--max-fps 60 --warmup
    3000`, or frames at 3 ms finish warm-up before any far tile shows.
  - Real bathymetry (NOAA) for the rivers and harbor; seawalls are a 4 m slope, not a vertical bulkhead.
  - Small structures in the footprint data stand in the street at Times Square (kiosks, subway entrances):
    filter or keep them in stage 3. Hudson Yards' open rail yard reads as a -27 m pit.
- [ ] **3. Streets and parks (terrain from map data):** needs stage 2 (the island is a flat mesh today, not
  a terrain). A bake writes ordinary terrain data (trails, paint, placements), editable by hand afterwards;
  no runtime generation. See "Ground paint from map data" and "Roads, curbs and markings" below.
  1. Roads as terrain trails (`TerrainTrails`): street centrelines with the asphalt layer, half-widths from
     the centreline data's `streetwidth`, a small sink depth so roadbeds sit below the blocks. Trails are
     shaded per pixel on every terrain level (sharp edges near and far), carved into cells as they load,
     and kept clear of ground cover and placements.
  2. Base paint for the rest from NYC Land Cover 2017: canopy and grass/shrub to grass, bare soil to soil,
     other paved to concrete; edges sharpened with the planimetrics (sidewalks, plazas, parking lots, parks).
  3. Curbs as stretched box placements of a curb prefab (15 cm, pivot at the base) along each straight run
     of the planimetric curb lines, corner radii as short segments, in a "Streetscape" layer with streamed
     colliders. Their vertical face hides the soft ramp the carved trail leaves and their colliders give
     the step. No sidewalk slabs: block interiors stay at terrain level.
  4. Lane markings and crosswalks: first test narrow trails (about 10 cm) on a road-paint layer (per-pixel,
     nothing floats); fallback thin stretched quad strips 1-2 cm above the road with a short view distance
     (~150 m). Lanes from the centreline data's `number_travel_lanes`; crosswalks at intersections between
     the curb lines.
  5. Park interiors from OpenStreetMap: paths, lawns, woods, water, ball fields (Central Park, riverside parks).
  6. Street trees (Street Tree Census, with species and trunk size) as placements in a terrain object layer.
  7. Weeds in cracked asphalt near parks and along curbs through the lushness channel; grass allowed back
     onto chosen trails for overgrowth.
- [ ] **5. City LOD and streaming:** the three rings in the table below; merging unique building shells per
  block (TerrainManager's far blocks only merge copies of shared prefabs); a clean swap so a building's near
  version hides its copy in the merged tile; skyline-only beyond ~6 km; lean static vertex format (see engine
  requirements).
- [ ] **6. Facade kits:** the 10-12 style kits below, assembled onto each building's real footprint and
  height; per-building variation (brick or stone tint, cornice, shopfront type, window pattern); roof features
  (water tanks, bulkheads, AC units) on low-rise. Placed as instanced terrain object layers. Research, module
  grammar, asset layout and the tooling plan: `.md/buildings_notes.md`.
  - [ ] BuildingKit follow-ups: try the inspector by hand (drag one and several objects into layers, undo,
    save and reload, a placed copy's override); every variation group is objects in the prefab (a building
    with three window variations has three sets of bays: fine for objects, heavy for 45,000 buildings, where
    the assembler should make only the chosen one); colour variations (dropped with the options: per-part
    material slots or a tint property); a hidden child's enabled flag is also saved as an override of that
    child (redundant with the choice).
  - Open from the city look and performance pass (2026-12-01/02; done items in todo_history.md):
    - [ ] Lane lines inside junctions are cleared on every side now, but the crowded Times Square junction
      still shows dashes in the box and broken crosswalk bars (overlapping roads drawing at once).
    - [ ] Remaining > 33 ms frames (~40 per 3.3 km on the Midtown loop) show no stage spike; several come
      in pairs 10 frames apart (a periodic task, or driver work outside the timed stages: PSO compiles,
      uploads).
    - [ ] Benchmarks: `--route` moves by time, so runs at different frame rates cover different distances;
      compare by camera position (fly.py prints the end position).
  - [ ] BuildingAssembly follow-ups: try the inspector by hand (kit, options, bay overrides, undo, save and
    reload, moving a building, picking it in the Scene View: its draws are runtime objects under it); footprints
    are rectangles (the real footprint's edges as faces next); colliders (none yet); a running
    building that moves keeps its shared draws where they were until its settings change.
  - [ ] Building tool follow-ups: outlines are still drawn on hidden bays (only hover and click respect
    what is in front); a kit's own overlay rule (the generated fire escapes) cannot be switched off per bay.
  - [ ] Next: the piece plan's steps 5-7 ("Buildings: pieces, outlines and hollow shells" below; 1-4 done
    2026-12-02: outline buildings, interiors, the records' buildings on their real outlines); then the
    other seven kits, colour variants per area palette, a lean static vertex (wall textures are in: CC0
    sets in world space, 2026-12-02).
- [ ] **8. Enterable buildings:** now part of the piece plan ("Buildings: pieces, outlines and hollow
  shells" below): every assembled building is a hollow shell with real openings (done); its interior
  option (floors and a stair core done 2026-12-02, with clear glass and colliders; modular interior pieces
  to come) is to be built near the player only (~100-150 m, step 5), upper floors elsewhere keep stage 7's
  fake rooms. "Extract building to prefab" (stage 9) remains for
  hand-made hero interiors. First trial: one building on the Midtown loop.
- [ ] **9. Editor tools for buildings:** select one building in the scene (needs stage 4); "Extract
  building to prefab"; snapping kit pieces (walls, floors, stairs) to a building grid, then drawing rooms and
  walls (the building tool's palette extended to interior pieces, piece plan step 6); rename `tools/build_city_blockout.py` to `generate_city_blockout.py` so the editor's asset generator
  runner lists it. Today the editor has general mesh editing (extrude, inset, bevel, loop cut, snapping),
  prefabs with overrides and object placement, but nothing building-specific and no boolean cuts.
- **10. Ruin and decay:** later, after the base city; moved to "Later: the setting" at the end.
- [ ] **10c. Roads everywhere as stitched mesh stamps (plan, 2026-11-30, replaces the carve plan):** the
  whole island is play area. Roads, sidewalks, curbs, plazas, slabs and manholes are stamps that bring
  their own authored mesh (few triangles, exact curbs, own material and UVs), and the volume terrain makes
  way for them and joins their edges into one continuous surface. Detail sampling (10a) stays for organic
  shapes (rubble, craters, collapsed streets, cliffs). Target: the game runs on a stronger machine than the
  development PC; the dev PC only has to stay usable for editing.
  Why not carving at 4x detail: surface nets meshes uniformly, so a flat 32 m road chunk at 4x is ~45,000
  triangles where an authored road piece needs a few hundred; a 15 cm curb still rounds over 0.25-0.5 m.
  1. **Stamp asset:** render mesh, collision mesh, the border found from the mesh's open edges, a
     transition band width (metres the stitch ramps over), and the signed distance baked from the mesh
     (TerrainMeshDistance) so the density, distant levels, picking and placement follow the stamp roughly
     where its mesh is not drawn.
  2. **Stamp placements:** in a terrain object layer, reusing instancing, per-axis stretch (a straight road
     piece stretches along its length), streaming and collider streaming; view distance per layer.
  3. **Cut and stitch** (in chunk meshing, within the stamp's view distance, any level including detail):
     clip the terrain's triangles exactly along the stamp's footprint (its outline seen from above, plus the
     band), giving a chain of edge points on the terrain surface; triangulate the band between that chain
     and the stamp's placed border (a zipper strip), ramping from the terrain's height and slope to the
     stamp's edge with normals blended across it; the band and the cut terrain go into the chunk's collider,
     the stamp keeps its own. Each chunk stitches the part of the outline inside it; both chunks of a shared
     face compute the same crossing points, so bands meet exactly. Beyond the view distance the stamp mesh
     fades and the uncut terrain (shaped by the density) shows.
  4. **Merged footprints:** touching stamps (road pieces end to end, an intersection meeting straights) are
     joined into one outline (2D polygon union, e.g. Clipper2, a free library) and only the outer edge is
     stitched; modular pieces have matching shared edges.
  5. **Road kit, brush and generator:** straight, corner, intersection and end pieces (sidewalk, curb,
     roadbed); a Road brush option (volume tools and the brush Volume section) lays them along a stroke and
     erases them with Shift; a generator places them for every street from the NYC centrelines (roadbed
     width from `streetwidth`), named `generate_*.py` for the editor's generator runner. Terrain trails
     along the same centrelines keep grass and placements off and shade worn edges.
  6. [x] **Grass and paint:** grass and placements keep off stamp footprints (overgrowth allowed back on purpose).
     Done 2026-11-30 (branch `city-10c-grass-detail`): `TerrainStampFootprints` (TerrainMeshStamp.h) is the
     ground under each stitched stamp seen from above (its border, `TerrainStampCut::inner`, in its height
     range, bin grid); `TerrainManager::GetStampFootprints(cell)` / `StampFootprintsAt` build it per cell
     from its and its neighbours' edits, cached until volume edits change. The band does not count: it is
     terrain ramping up to the stamp, shaded as ground, and plants up to the kerb read as the pavement's
     edge. GrassField: procedural tiles and GPU blades keep off (`growOnStamps`, Grass | Tiles, default off;
     tiles and blades rebuild when the stamps change). Place brushes (stroke and region) keep off
     (`.brush` Placement `onStamps`, "Place on stamps" in the brush inspector; written only when set).
     Existing placements under a new stamp are removed (`TerrainManager::ClearStampFootprint`, run by
     `AddVolumeEdit` with followObjects, as the Mesh stamp tool adds them): they were placed for the ground
     the stamp now covers and would stand in its mesh; hiding them would need a per-placement flag to tell
     them from overgrowth placed on purpose; undo brings them back with the scene. The editor's single
     prefab Scatter tool still places where it is clicked. Test: TerrainEditingTools `TestStampsKeepPlantsOff`.
     Not tried in the editor by hand yet; blades sample the footprint on their 1 m paint grid, so up to
     ~0.5 m of thinning blades can reach past a border.
  Limits: footprints are outlines seen from above, so only stamps without overhangs stitch (roads, slabs,
  plazas, rail beds); cliffs and overhangs stay volume edits.
  Still needed from 10b for the rest of the terrain near the player: faster detail meshing (done: ~0.1-0.16 s
  a 4x chunk on one thread, see 10b), the distant-terrain hand-over, and simplifying detail chunks
  (error-limited edge collapse, chunk-face vertices fixed) so flat detail ground also stays low in triangles.

### Buildings: layers, LOD and kits (2026-11-30)

**Why not one prefab per building in a terrain layer.** Object layers draw instanced batches: one scene
object per prefab, mesh part, LOD level and cell block, at ~2 ms of CPU per 1,000. Unique buildings share
nothing, so each would be its own batch. The game's 3 loaded rings (about 7x7 cells of 128 m) hold
1,500-3,000 Midtown buildings, which with 3 LOD levels is 4,500-9,000 batch objects, 9-18 ms a frame. Layers
pay off for what repeats: kit pieces and street props.

| Distance | Representation | Mechanism |
|---|---|---|
| 0-250 m | kit facades, props, enterable prefabs | terrain object layers (instanced) |
| 250 m-1.5 km | textured shell per building | unique shells merged per block |
| 1.5 km+ | the current merged tiles, then skyline only | merged tiles |

**How much repeats** (measured from the footprints and MapPLUTO, 40,506 Manhattan lots with buildings):

- Whole buildings, grouped by width (2 m), depth (5 m) and floors (3.5 m): 33 shapes cover half of all
  buildings (the row buildings on standard 16-25 ft lots: 8,004 are 8 m wide, 7,423 6 m, 5,275 7 m, 4,342
  5 m), but 80% needs 355 shapes, 90% needs 1,068, and 2,604 are one-offs. Whole-building prefabs only suit
  the row-house half; the plan keeps every real footprint instead.
- Type x era x floor band: 315 combinations; 32 cover 80% of buildings, 61 cover 90%. One combination
  (walk-up apartments, 1900-1939, 4-6 floors) is 9,735 buildings, a quarter of the island. Eras: 24,038
  from 1900-1939, 9,468 before 1900, 6,552 after 1940. Floors: 23,739 have 4-6, 9,072 have 1-3, 716 over 30.
- Unique: 949 individual landmark lots; 11,842 lots in historic districts.

**Style kits** (each a few dozen pieces: wall bays of one window by one floor, about 3.5 x 3.5 m, corners,
cornices, entrances, shop windows, roof parts), chosen per building from its MapPLUTO class, year and
floors:

| Kit | Covers |
|---|---|
| Brick tenement walk-up | the dominant pre-war walk-ups |
| Brownstone / row house | pre-1900 houses, historic districts |
| Pre-war elevator apartment | 7-30 floor masonry blocks |
| Cast-iron / loft | SoHo, Tribeca, Flatiron |
| Shopfront ground floors | mixed residential-and-store, retail |
| Art deco tower | 1920s-30s high-rise |
| Post-war brick | 1940-79 slab and tower blocks |
| Glass curtain wall | 1980+ offices and condos |
| Institutional / religious | churches, schools, hospitals |
| Industrial / garage | warehouses, garages, utilities |

About 400-500 prefabs in all, each placed thousands of times. Rough estimate, not measured: Manhattan's
walls come to about 4 million facade bays, about 300,000 of them within the loaded rings; a GPU instancing
load rather than a per-object CPU cost. To check with a one-block kit test before building all kits.

### Buildings: pieces, outlines and hollow shells (plan, 2026-12-02)

User direction (2026-12-02): kits as wall, corner, roof, ground-floor... pieces that flex to different
lengths, so any building with flat faces assembles in most configurations; buildings built as walls with
hollow interiors, with the option to add modular interior floors and pieces.

**Why:** BuildingAssembly takes a rectangle (width, depth). Measured on the records: 51 % of buildings are
rectangles (fill >= 95 % of their minimum rectangle; 35 % of the footprint area), 34 % near-rectangles
squared off (0.8-0.95; 35 %), and 15 % irregular (< 0.8: L, U, T, courtyards, Broadway's wedges), which are
the big buildings, 30 % of the built area, and stay boxes today.

**Pieces per kit (roles; generated by building_kit.py, hand-made ones replace them by name):**

| Piece | Flexes | Used for |
|---|---|---|
| Wall bay per floor band (ground, typical, top), with a real window opening, frame and glass, inside and outside faces (~0.3 m apart) | along its length, ~+-15 %, so whole bays fill an edge | facades |
| Plain wall (both faces) | any length and height | party walls, short edges, the rest of an edge |
| Ground pieces: entrance (door opening), shopfront (glass opening), ground window, garage | as a bay | the street floor |
| Crown: cornice or parapet | along its length | the top of each edge |
| Outer corner (pier, column, quoin) | in height | covers the joint of two edges meeting outward at any angle (as wide as the wall is thick at least, so walls never bend or mitre) |
| Inner corner | in height | the inside of an L or a courtyard |
| Crown corner (cap) | none | covers the crown's joint (no mitred cornices) |
| Acute nose | in height | wedge tips under ~60 degrees |
| Roof: slab, parapet, ceiling face | generated from the outline | any polygon; roof props placed inside it |
| Interior: floor slab and ceiling | generated from the outline inset by the wall | the interior options below |
| Interior: stair/elevator core, partition wall, door, corridor, room props by room type | as walls; the core by footprint and floors | the interior options below |

**Assembly rules (any flat-faced outline, simplified: jogs under ~1 m merged):** every edge is a facade:
corner pieces at its ends, whole bays stretched between them, the rest plain wall; floors line up around
corners (the same floor heights on every edge); street-facing edges get the full kit (the entrance on the
longest, shopfronts, cornice), party walls plain, rear and courtyard edges plain windows; setbacks and
podiums are stacked tiers (each a smaller outline with its own walls, corners and roof). Bays are addressed
(edge, column, floor), so the building tool, overrides and overlays carry over; a rectangle is a four-edge
outline. Not covered: sloped walls (mansards), overhangs (bay windows, oriels): their own pieces later;
curves as short straight edges.

**Interior option (BuildingAssembly setting, per building):**

| Option | Built | For |
|---|---|---|
| None | the shell; windows keep the fake-interior glass (stage 7) | most of the city |
| Floors | slabs and ceilings at every floor line | buildings seen into or entered |
| Floors + core | and a stair/elevator core with a doorway per floor | enterable buildings |
| Modular | and interior pieces on a room grid: partitions, doors, corridors, room props by room type (shop and lobby on the ground floor, apartments or offices above, by land use) | hero buildings, play spaces |

With an interior the glass turns clear (the real floors show); interiors and their colliders are built near
the player only (~100-150 m), the shell's inside faces cost little elsewhere (back faces culled from
outside), and the distance rings (stage 5) drop to outside faces, then merged shells.

**Steps:**
- [ ] 5. Interiors near the player only: built and removed by distance with their colliders (today an
  interior is a per-building setting, built wherever it is on). Also: walk the stairs in play (0.18 m
  steps; the engine has no character step height), check the tower lobby's ceiling wedges at the core's
  top (shadow artifacts?).
- [ ] 6. "Modular" interiors: interior pieces and a room grid, room types by land use, the building tool's
  palette for interior pieces (stage 9).
- [ ] 7. The building tool on outlines: edges in the bay outlines, draw or edit an outline in the Scene View,
  set floors and tiers there; the rectangle (width, depth) as a four-edge outline (one assembler path).
- [ ] Later in the plan: the acute nose piece (a wedge tip's ground plinth pokes past the corner); plaster
  on the inside half of reveals; tiers for the city's setback buildings (the records have one roof height:
  needs the 3D building model or LiDAR roofs); move the road test's "City aerial" camera (now inside a
  tower).

### Ground paint from map data (2026-11-30)

**Engine limits.** Terrain paint stores per-layer weights on a grid finer than the 4 m heights:
`paintResolution` is samples per 4 m square (4 gives 1 m, 8 gives 0.5 m), saved as 8-bit weights. At most
**6 painted layers** per terrain (`TerrainLayerArrays::MaxLayers`). 1 m paint over the island is about
350 MB raw for six layers before compression, streamed per cell; 0.5 m is four times that. Use 1 m.

**Layer set (6):**

| Layer | Source |
|---|---|
| Asphalt (cracked) | Land Cover roads, planimetric roadbed |
| Concrete sidewalk / plaza | Land Cover other paved, planimetric sidewalks and plazas |
| Grass / overgrowth | Land Cover canopy and grass/shrub, parks |
| Soil / mud | Land Cover bare soil, tree pits, park beds |
| Gravel | empty lots, construction sites (later also rubble, with the setting) |
| Paving stone / brick | older streets and park paths (OSM, planimetrics) |

The grass and foliage systems grow on the painted grass layer, so overgrowth follows the paint. Lushness
adds weeds to asphalt without a seventh layer.

**Data:**

| Data | Gives |
|---|---|
| NYC Land Cover 2017 (6-inch raster classified from LiDAR and aerial photos) | tree canopy, grass/shrub, bare soil, water, buildings, roads, other paved |
| NYC Planimetrics | roadbed, sidewalk, curb lines, medians, plazas, parking lots, park and open-space polygons |
| 2015 Street Tree Census | 683,788 trees citywide with species and trunk size |
| OpenStreetMap | park paths, lawns, woods, water, ball fields |

**Paint cannot do:** curbs (a sidewalk is ~15 cm above the road; a 4 m height grid cannot hold a sharp
step), so curbs are mesh strips along the curb lines; lane markings and crosswalks (too thin for 1 m paint),
so narrow trails or thin meshes.

### Roads, curbs and markings (2026-11-30)

| Feature | How | Why |
|---|---|---|
| Road surface and grading | terrain trails along the street centrelines | shaded per pixel on every level, carved into cells, ground cover keeps off |
| Curb step | stretched box placements along the curb lines, streamed colliders | the volume terrain (surface nets, 1-2 m samples) rounds a 15 cm step into a 1-2 m ramp |
| Sidewalks | terrain level (block interiors), concrete paint | the carved road sits lower; no slabs needed |
| Lane markings, crosswalks | narrow trails on a road-paint layer (to test), else thin quad strips | colour, not shape; the engine has no projected decals |

Open questions: whether trails about 10 cm wide render cleanly and what thousands of short marking segments
cost in the trail network (bin grid); a road-paint layer uses one of the 6 paint layers.

Superseded by "Road system" below (2026-11-30): markings and curbs are not placed objects.

### Road system (2026-11-30; phases 1-2 done 2026-12-01)

- Road system, open follow-ups (phases 3-5 done parts in todo_history.md):
  - Run `tools/city_streets.py --roads-only` where the city caches are (`.local/city/lanes`, `ground.npz`:
    not on the dev PC) so the city scene's highways and ramps lose their curbs; then re-export the roads and
    count the open curb lines again (1,469 before).
  - Phase 5 rest: a bake (the proposal's "bake writes the carve, paint and curb meshes": today the carve,
    paint and curbs are derived from the Roads at load, editable as Roads); preset thumbnails or a
    cross-section preview in the inspector; a T end follows its road's length share, so it slides when the
    road gets longer or shorter (keep its distance from the nearer end instead?).
  - Open from phase 4: gore areas as painted islands (chevrons) rather than plain asphalt; the network build
    computes the corners twice (fills, then curbs: share them); roads crossing at a grade (carve depths of
    neighbouring roads differ). Colliders added but not yet walked; curb cost
    unmeasured (captures were at the 60 fps cap). In the city data Broadway has no road south of 47th Street
    (Times Square plazas), so the gap reported there was not a shallow crossing.

Proposal as written 2026-11-30:

User direction: road paint, crosswalks and other markings are part of the road surface material, repeating along
the road's direction; no box objects, no raised geometry. Curbs are curvable objects that join seamlessly along
the road paths. Roads are paths with scripts that paint and bake them, connectable, and able to morph.

Research (sources in the conversation of 2026-11-30):
- Road networks in city builders are a graph: segments (curved centreline) between nodes; a node joining three
  or more segments is a junction, whose geometry is generated (Cities: Skylines). Centreline plus width loses
  lane intent at splits and merges; a cross-section profile at each connection point (lanes with type and width:
  travel, parking, bike, median, sidewalk) makes connections explicit and junctions transitions between
  profiles, with no special cases (Sandbox Spirit, "Data structures of roads"; ASAM OpenDRIVE's lane model).
- Markings: either geometry decals swept along the spline (z-fighting, extra draws, the dropped first try) or
  drawn in road space by the surface material: u across, v along the road (tiling by arc length, independent of
  spline segments), lines from the profile (lateral position, dash, double), widened with distance so they
  stay visible. Rendering roads into a terrain runtime virtual texture blends them once per page, so the cost
  per pixel stays one sample and there is no clipping or z-fighting (Unreal RVT roads, Easy Decal Roads RVT,
  BeamNG DecalRoad).
- Curbs: swept profile meshes along the road edge (spline mesh), continuous through junction corners; the
  terrain cannot hold a 15 cm step (Unreal forum reports: landscape resolution vs 20 cm curbs, cracks between
  spline mesh pieces unless end frames are shared).
- Road placement tools (Ghost Recon Wildlands, GDC 2017): roads added to the network one at a time by a
  cost-driven pathfinder that follows the terrain, designers setting waypoints and road types.

Proposal (phases):
1. Data model: a RoadNetwork with nodes and segments. A segment is a SplinePath plus a Road script with a profile
   at each end (lanes: type, width, edge marking none/solid/dashed/double, colour; the sidewalk and curb are lanes
   too); widths morph along the segment between the two profiles. Ends snap to nodes; a node with three or more
   ends is a junction whose outline comes from the meeting profiles (curb corner radii as fillets).
2. Surface: the terrain shader (and the terrain virtual texture fill) samples a road-space frame from the network
   (distance across, arc length along, segment or junction id), shades the road material tiled along it, and
   draws markings from the profile: lane lines, dashes by arc length, centre lines, crosswalks and stop lines on
   junction approaches, wear and gaps by noise. Junction interiors draw plain asphalt with crosswalks.
3. Curbs: a swept curb profile (face, top, gutter lip) along each segment's curb lane and around junction
   fillets, sharing end frames so pieces join without cracks, with colliders; streamed by cell. Replaces the curb
   boxes; the sidewalk stays terrain level, the roadbed carved below it.
4. Terrain: the network carves and grades the roadbed (generalising today's trails), paints, and keeps ground
   cover and placements off, as trails do.
5. Editor: draw a road by placing points, choose a profile preset, connect ends to nodes, junctions rebuild
   live; bake writes the carve, paint and curb meshes.
6. City import: `city_streets.py` builds the network from the centrelines (profiles from width, travel and
   parking lanes, direction) and the curb lines, replacing the street trails and curb boxes; park paths become
   narrow road profiles (no markings).

### Later: the setting (destruction and post-apocalyptic theming)

Not now: these come after the base city above is in good shape (user, 2026-12-01). Collected here so base work
leaves room for them.

- [ ] **Ruin and decay (was stage 10):** collapsed or broken-off buildings (cut heights plus rubble), collapsed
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
