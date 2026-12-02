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

- [x] **0. Research:** sources, tools, distances and counts (above).
- [x] **1. Blockout scene:** `tools/build_city_blockout.py` fetches the data into `.local/city` and writes
  `Engine/Core/Assets/Scenes/City/manhattan_blockout.scene`: island ground with seawall, water, sun, haze,
  flight explorer, four viewpoints. Sources and counts in `Engine/Core/Assets/City/Manhattan/source.json`.
- [x] **1a. Box placements (2026-11-30):** ordinary buildings are placements of one unit box prefab per
  facade tone (`City/Manhattan/Prefabs/BlockoutBox_{Brick,Stone,Concrete,Glass}.prefab`, pivot at the base
  centre) in a "Buildings" TerrainObjectLayer, stretched to the footprint's rotated box and roof height.
  Footprints filling less than 85% of their rotated box are split into up to 8 non-overlapping boxes; each
  building's roof is raised 0-30 cm (from its BIN) so overlapping neighbours never share a roof plane.
  Buildings over 200 m and named landmarks are separate objects with their true footprint. Replaces the 275
  merged tiles. Later stages swap the boxes for kit building prefabs.
  Interleaved A/B against the merged tiles (Vulkan, 1280x720, 4 viewpoints, 2 rounds of 200 frames, same
  binary): frame median 7.50 / 9.70 / 12.23 / 7.86 ms against 8.18 / 9.23 / 12.53 / 8.20 ms (Harbor, Uptown
  aerial, Times Square street, Hudson overlook), so 0.3-0.7 ms faster in three views and 0.5 ms slower from
  the air; p95 lower in three. Render CPU rose 0.7-1.1 ms (1.7-2.0 ms) despite fewer draws (30-94 against
  167-266); GPU instance culling adds 1.1-1.9 ms; scene start 0.5 s sooner (1.9 s). Every box is submitted as
  a candidate, so the per-instance occlusion gain at street level is smaller than estimated.
- [x] **1b. Street camera route:** "Midtown loop" follows the NYC street centrelines (7th Ave, Central Park
  South, 5th Ave, 42nd St; 3.9 km, closed, eye 1.7 m (average eye height), at least 8.9 m from any
  footprint). Its PathCamera
  takes over the view on Play at 12 m/s; `GameBackendCapture --route "Midtown loop"` drives it.
- [x] **2. Ground (2026-11-30):** `tools/city_ground.py` (run before `build_city_blockout.py`).
  - Frame: the world is turned 28.9 deg so +z runs up the avenues and +x across them (user's choice over growing
    the map); everything goes through `city_ground.local()`. Terrain: 128 m cells (32 x 4 m), cells -98..98 on
    both axes (25.2 km square; -89..89 at first missed Governors and Liberty Islands and Inwood, which run
    to cells -95 and 91), heights in NAVD88 m (the DEM's and the footprints' datum), water plane at 0.
  - Heights from the USGS 3DEP ImageServer (public domain; user's choice over the NYC 1 ft LiDAR DEM): 4 m over
    the island band (|x| <= 4.8 km: the island, both rivers, the facing shores), 16 m over the rest; 113 MB
    cached in `.local/city/dem2`. Tiles are sampled by the extent the service returns (it widens a requested one
    to keep pixels square: tiles were misregistered by up to 55 m before); the build refuses to write if tile
    edges step more than the terrain does (now 0.09 against 0.06 m median).
  - River bed: low ground joined to the map edge is water; the bed drops 3 m at the shore and deepens 0.12 m per
    m to 15 m (the DEM has no bathymetry). Water 16.4% of the map; land up to 121 m.
  - Writes `City/Manhattan/Terrain/world.heights` (version 3, full resolution everywhere: 91 MiB) and
    `world.paint` (gravel ground, sand river bed: 2 MiB), both in Git LFS. The scene's flat island mesh is
    replaced by a TerrainManager ("Manhattan terrain", the landscape's settings without its object layers).
  - Buildings stand on the lowest ground along their footprint (0.3 m below it), roofs at the surveyed ground
    elevation plus roof height; the 105 on piers stop 1 m below the water. Viewpoints and the Midtown loop are
    heights above the ground there. Counts unchanged (45,033 buildings, 76,252 boxes, 90 special).
  - Checked: captures of the four viewpoints (`.local/city/cap/*`).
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
  - [x] **Parts 1 and 2 (2026-11-30):** `tools/city_streets.py` (after `city_ground.py`, before
    `build_city_blockout.py`; it also updates the scene in place). Data in `.local/city/streets` (NYC Open Data,
    inside the island band): Planimetric Roadbed (i36f-5ih7, 20,142 polygons), Sidewalk (52n9-sdep), Open Space
    (Parks) (y6ja-fw4f, 3,592), Street Centerline (inkn-q76z: Manhattan, ground level, street, highway, ramp,
    alley and U-turn: 9,941 segments).
    - Paint (`world.paint`, 3.3 MiB; it moved here from `city_ground.py`): concrete, river bed (sand), asphalt,
      grass, from roadbed and park coverage sampled at 2 m on the 4 m grid (25.2 km2 of roadbed, 13.4 km2 of
      park in the band). Base paint comes from the planimetrics rather than Land Cover 2017 (no raster
      download); concrete and asphalt are untextured materials (`City/Manhattan/Materials/terrain_*.material`,
      lushness off) until there are textures.
    - Trails: 1,903 street runs (one per connected run of each street, 11,659 points), asphalt layer, half
      the surveyed street width (at least 3 m) plus a 0.6 m soft edge, sunk 0.15 m, in a "Streets" group.
      The trails are 7.3 MiB of the scene (8.0 MiB with stage 4's streamed buildings).
    - Fixed on the way (Object.hlsl): a terrain layer without an albedo map added no colour to near ground,
      so plain-colour layers drew black; it now shows its colour as the distant tiles do.
    - Checked: top-down overlay of paint, footprints and trails at Times Square (aligned); captures at Times
      Square street level, over Midtown and the Uptown aerial.
  - [x] **Parts 3 and 6 (2026-11-30):** `tools/city_streets.py` also fetches the planimetric Curbs (5xvt-8cbk,
    51,827 lines in the band) and Manhattan's living street trees (2015 Street Tree Census, uvpi-gqnh: 62,427),
    cached in `.local/city/streets`, and writes their placements to `.local/city/streetscape.json`. They stream
    with the TerrainManager's cells from the shared object archive (`Terrain/world.objects`, 8.6 MiB with the
    buildings): `build_city_blockout.py` writes all three layers (hooks marked "city_streets"); `city_streets.py`
    also replaces only its layers in place.
    - "Streetscape": 185,511 stretched concrete boxes, one per straight run of each curb line (simplified at
      0.25 m), 0.15 m across, from 0.1 m below the carved roadbed to 0.02 m above the sidewalk; streamed
      colliders (128 m squares, radius 1); view 400 m. Reuses `BlockoutBox_Concrete` (no curb prefab yet).
    - "Street trees": woodland prefabs by trunk diameter (under 6 in: upright broadleaf, small oaks; 6-14 in:
      slender broadleaf; over 14 in: medium oaks), scaled to a crown radius of 1 m + 0.18 m per inch from the
      measured crowns (0.6-1.6); view 1.5 km. Species are not mapped yet (planes, honeylocusts and pears all
      read as these).
    - Checked: top-down overlay at Times Square (curbs on the roadbed edges, trees along the sidewalks), a
      street-level capture on W 81st St, a blockout rebuild keeping all three archive layers.
  - [x] **Parts 5 and 7 (2026-11-30):** `tools/city_parks.py` (called by `city_streets.py`): one Overpass query
    over the band, cached in `.local/city/parks/osm.json` (OpenStreetMap, ODbL).
    - Paint gains a fifth layer, forest soil. Off the roadbed: water (lakes, the reservoir) takes the bed layer
      (no water surface, as the rivers); playgrounds, courts, tracks, plazas and bare rock concrete; dirt fields,
      dog runs and wetland soil; parks, lawns and woods grass, woods with 45% soil. Areas apply in the whole
      band (housing lawns too); 23.6 km2 green, 8.7 km2 woods.
    - "Park paths" group: 4,694 trails (22,582 points) on Manhattan's islands (`island_mask`: Manhattan,
      Randall's and Wards, Roosevelt, Governors, Liberty, Ellis), asphalt, concrete or soil by surface; the scene
      grows to 23 MiB.
    - "Park trees" layer: 6,824 mapped trees in parks and 26,390 scattered in woods (7 m jittered grid, clear of
      paths, water and mapped trees), oaks and broadleaf (conifers where needle-leaved), crowns 3-6.5 m.
    - Weeds (part 7): the lushness plane (patchy noise times nearness to green ground, 30 m falloff, and the
      curb lines) with asphalt's lush tint lighter than 1 (weedy green) and concrete's mossy.
      `Material::lushTint` takes up to 4 (packed with a power-of-two exponent in bits 25-26 of the GPU tint).
      Paint 11.2 MiB.
    - Checked: top-down overlay of Central Park (the Lake, the Ramble, the Mall, ballfields); captures on Sheep
      Meadow, over the park's south end and inside the park by Central Park West.
  - [x] **Part 4 and the curbs are being reworked as a road system** (2026-11-30, user): no box objects or raised
    geometry for markings; road paint, crosswalks and other markings belong to the road surface material, laid
    along the road's direction; curbs are curvable, seamlessly connected objects along the road paths; roads are
    paths with scripts that paint and bake them, connectable and able to morph. A first try with marking boxes
    (159k) was dropped. The curb boxes also stand as white walls along the sunken Central Park transverses
    (each box spans the lowest to the highest ground). Research and design below ("Road system"), then build.
  - [x] Open from parts 1-3 and 6 (updated 2026-12-01): paved plazas in the Parks data (Father Duffy Square at
    Times Square) paint as grass (sort by the data's feature codes); species-matched street trees. Both need a
    `city_streets.py` run, and its caches (`.local/city/streets`, `parks`, `ground.npz`) are not on the dev PC.
    Load and frame cost of the 4,612 Roads, their junction fills and the swept curbs (which replaced the 1,903
    trails and 185k curb boxes) are unmeasured: the city scene stalls the dev PC, so measure on the target
    machine. Part 4 is now the road system.
- [x] **4. Building records and layer (2026-11-30, branch `city-stage4-buildings`; not yet checked in an
  engine run):**
  - Records: `City/Manhattan/buildings.records` (engine binary asset, 10.6 MiB, Git LFS), one per building
    keyed by BIN: BBL, footprint outlines, base, roof, height, surveyed ground, floors (MapPLUTO, else
    estimated at 3.5 m), year, land use, building class, address, historic district, landmark, style kit,
    damage state, its box centres and layer or its special object and mesh. MapPLUTO (`64uk-42ks`) and the
    footprints' BBLs are new cached fetches (`.local/city/mappluto`, `.local/city/bbl`, `--refresh`); 44,991
    of 45,033 buildings have lot data. Style kit from class, year, floors and historic district (first pass).
  - Scene object "Building records" (`CityBuildingRecords`, `Assets/Scripts/City`): reads the records and
    keeps per-building style kit and damage overrides, saved with the scene (undo, save, and a rebuild of the
    blockout keeps them). Selecting a box shows its record in the placement inspector
    (`TerrainPlacementHandle::AddInspectorSection`), with style kit and damage as combos; the component's own
    inspector finds a building by BIN. Boxes link to records by position (box centre within 5 cm, else the
    footprint holding it), not by placement id (archive placements get ids on load).
  - Streaming: "Buildings" (up to 60 m) is a layer of the TerrainManager's cells from
    `Terrain/world.objects` (2.5 MiB, Git LFS), colliders streamed as before (template: 128 m squares,
    radius 1); far blocks draw the boxes beyond the loaded cells out to `farObjectRadius` 48 (6.1 km),
    through a per-asset cull distance now saved in a layer's objectLods ("Hide beyond a distance" in the
    inspector). "Skyline buildings" (scene layer, 4,255 boxes, 30 km) keeps the buildings over 60 m (it also
    held 223 boxes beyond the terrain's cells until the map grew to cells -98..98). Far
    blocks no longer make prefab colliders. Scene file 8.3 MiB to 0.65 MiB.
  - Test: `.local/tests/CityBuildingsTests.cpp` (archive v4 round trip, cull distance, archive plus skyline
    layer identical to the single layer, layer template and colliders, records lookups and overrides through
    a scene save and load).
  - Open: check in the engine (far blocks' look and cost from the air, cell handover of boxes, collider
    streaming in cell layers, selecting a box in a loaded cell); boxes wider than a cell keep their collider
    only while the camera is within one cell of the cell holding their centre; the records drive what the
    near rings place (stage 6). See "Buildings: layers, LOD and kits" below.
- [ ] **5. City LOD and streaming:** the three rings in the table below; merging unique building shells per
  block (TerrainManager's far blocks only merge copies of shared prefabs); a clean swap so a building's near
  version hides its copy in the merged tile; skyline-only beyond ~6 km; lean static vertex format (see engine
  requirements).
- [ ] **6. Facade kits:** the 10-12 style kits below, assembled onto each building's real footprint and
  height; per-building variation (brick or stone tint, cornice, shopfront type, window pattern); roof features
  (water tanks, bulkheads, AC units) on low-rise. Placed as instanced terrain object layers. Research, module
  grammar, asset layout and the tooling plan: `.md/buildings_notes.md`.
  - [x] **First kits and a test street (2026-12-01):** `tools/building_kit.py` writes `Assets/Buildings`
    (`Kits/<Kit>/kit.json` + `Modules/<role>.mesh`, `Props/Roof`, `Materials/kit_vertex.material`): brick
    tenement (shopfront, residential entrance 3 steps up, raised ground window, window bay with stone lintel and
    sill, blind wall, bracketed metal cornice, two-bay fire escape), brownstone (garden level behind an areaway
    railing with a tall parlour window, high stoop with cheek walls and a door hood, hooded upper windows, wood
    cornice) and cast-iron loft (storefront between columns on a loading platform, door with side steps, big
    windows between pilasters, heavy cornice); roof water tank, bulkhead and slab. Modules are vertex-coloured
    boxes on one material (blockout quality), 0..bay wide, pivot bottom left of the facade plane, +z out;
    ground modules carry their steps. `assemble()` lays a kit on a rectangular building (bays stretched to the
    frontage, entrance by the kit's rule, floors, cornice, fire escapes, blind sides, windowed back, roof
    props by seed). The road test scene's "Kit row" (`road_test_scene.py`) has seven sample buildings; views
    "Kit row street" and "Kit row aerial".
  - [x] **Buildings as prefabs (2026-12-01; user: the builder should create prefabs, and they can be
    edited):** `write_building_prefab` writes each assembled building to `Assets/Buildings/Prefabs/<Kit>/`
    (an object per module under the building's root); Kit row places prefab instances. Hand edits survive:
    `Prefabs/generated.json` keeps the hash of what the script last wrote to each prefab, and a prefab whose
    file differs (edited in the editor) or that the script did not make is kept and reported; unedited ones are
    rewritten so kit changes reach them (`--force` in building_kit.py, `--force-buildings` in
    road_test_scene.py, rewrites anyway). Checked: an edit kept on a re-run and restored by the force option;
    the Kit row capture unchanged.
  - [x] **BuildingKit component: variations of one building (2026-12-01; user: a "kit" component holding
    lists to select from, then: options as layers that objects are dragged into, children coming along, for
    custom objects such as lamps, ladders and scaffolding as children of the prefab):**
    `Engine/Core/Components/Buildings/BuildingKit` on a building's root: slots, each a set of layers, a layer a
    set of the building's own objects (paths of names below it; a parent covers its children). In each slot
    the chosen layer shows and its other layers hide (`Object::Disabled`, so a group hides with everything in
    it); objects in no layer always show; an empty layer shows nothing ("None"). The choice is a layer or by
    placement (world position and seed), so copies of one prefab vary on their own; a placed copy's choice is
    a prefab override. Applied on change before drawing (`SceneFramePreparation`). Inspector: Shows per slot,
    slot and layer names, each layer's objects (with how many lie below, missing ones in red, x to remove),
    drop objects from the Hierarchy onto a layer or onto "New layer" (with the inspector locked, a dragged
    object of a multi-selection brings the whole selection: `IInspectorUi::EditorSelection`, the primary
    Hierarchy's), "Show every layer" while editing. Hidden objects do not draw and shown ones share meshes,
    so variations draw instanced. `building_kit.py` builds each prefab as "Structure", a group per variation
    ("Windows - White sash": every window bay in white sashes; shopfront signs, cornices) and per extra
    ("Extras - Scaffolding" over the front, "Extras - Wall lamps" by the entrance), with slots Windows,
    Shopfronts, Cornice and Extras (None, Scaffolding, Wall lamps). Kit row's south side is one tenement prefab
    placed six times ("Kit row south" view). Test: `.local/tests/BuildingKitTests.cpp`.
  - [x] **Glass towers (2026-12-01; user: tall buildings with large reflective glass, reviewing New York's
    skyscrapers):** references in `.md/buildings_notes.md` "Towers: references" (Lever House, Seagram, 1961
    tower-in-plaza zoning, One WTC's 1.52 x 4.06 m units, Hudson Yards, One Vanderbilt, 432 Park's window
    wall). Three kits: modernist glass slab (bronze glass, deep bronze I-beam fins, dark spandrels, 3.81 m
    floors, 7 m lobby), contemporary tower (near-flush silver-blue units, fritted slab band, 4.064 m floors,
    9 m lobby), residential window wall (grey glass between concrete slab edges, 3.2 m floors). Curtain-wall
    modules are two parts, frame (kit material) and glass (`Materials/glass_*.material`: metallic 0.8-0.9,
    roughness 0.04, reflecting the scene's sky; vision and spandrel glass by vertex colour), in blocks of 4 bays
    x 4 floors (and 1-floor blocks) so a tower is a few hundred objects. `assemble_tower`: glass on all four
    sides, lobby with an entrance and canopy on the front, corner columns, a crown (Crown slot: louvered
    screen or glass parapet), podium and setback tower, rooftop plant; Extras slot: none or an antenna. Kit
    row's east end: a slab on a 10 m plaza (32 floors), a podium tower (46), a residential tower (36); views
    "Towers street" and "Towers aerial".
  - [x] **Real buildings on real footprints, first step (2026-12-02):** `tools/city_assembly.py` turns the
    building records in a box into BuildingAssembly settings: the kit by style, the lot (minimum rotated
    rectangle, front on the nearest street, now the city scene's Road centrelines instead of the
    `.local/city/streets.json` cache), overlaps trimmed tallest first, floors from the height, corner lots'
    open sides windowed (new `BuildingAssembly::sideWindows`, 1 left, 2 right: window bays over the side
    instead of the blind party wall); buildings that stay boxes keep the archive's and the skyline layer's
    boxes, and towers with their own mesh stay as them (city_kit_test.py's rules, which it reuses). Road
    test: "City excerpt buildings" (Times Square: 47 assembled, 25 boxes, 2 special towers; 24 corner lots),
    view "City buildings aerial". Test: BuildingAssemblyTests (windowed side). Not yet: the whole city
    (45,000 components each drawing for itself is too many: assembled buildings must stream with the
    terrain's cells and share draws, stage 5); large lots read as one long tenement (a lot this wide is
    several buildings in reality, or a pre-war elevator block: kits for those, stage 6); tower setbacks and
    podiums from the record's height and lot; per-building colour variants.
  - [ ] BuildingKit follow-ups: try the inspector by hand (drag one and several objects into layers, undo,
    save and reload, a placed copy's override); every variation group is objects in the prefab (a building
    with three window variations has three sets of bays: fine for objects, heavy for 45,000 buildings, where
    the assembler should make only the chosen one); colour variations (dropped with the options: per-part
    material slots or a tint property); a hidden child's enabled flag is also saved as an override of that
    child (redundant with the choice).
  - [x] **City kit test (2026-12-01):** `tools/city_kit_test.py` writes `Scenes/City/manhattan_kits.scene` (not
    committed; the city scene is untouched): the 753 buildings in 1 km around Times Square on the six kits by
    style (574 kit buildings; institutional, industrial, special, irregular and small lots stay boxes), a
    rectangle fitted to each footprint with its front on the nearest street (`.local/city/streets.json`),
    tallest first with overlaps trimmed or dropped, windowed sides on corner lots and plazas. Every module is
    a placement in a "Kit buildings" layer of `world_kits.objects` (or `--whole-prefabs`: a prefab per
    building). It found: the quadratic trail rebuild that hung the city at Play, kit glass invisible in
    terrain layers (custom shader vs shared parts) and whole-building prefabs never finishing; all fixed
    (shared geometry per mesh file, parts grouped per draw). Times Square: 24.7 ms with kits, ready in ~40 s.
    Layer prototypes are now compact part lists (whole-building prefabs: 6.3 GB, ready ~33 s, exit 5 s; module
    placements 3.3 GB). Left: styles without a kit borrow the tenement or loft.
  - Open from the city look and performance pass (2026-12-01/02; done items in todo_history.md):
    - [ ] Far flicker (2026-12-02: textures had raised it; aerial 0.131 -> 0.059 %, Times Square street 0.097
      -> 0.069 % of pixels): building materials take a distance mip bias (0 at 40 m to 1.5 at 200 m,
      Material | Texture LOD, building_materials.py); the last kit level has flush opaque window panes and
      solid crown screens (building_kit.py). Left: a far tenement's narrow side seen at a grazing angle, where
      the window columns themselves (1.9 m) go under a pixel: needs a farther level with the windows as
      texture on a flat wall.
    - [ ] Lane lines inside junctions are cleared on every side now, but the crowded Times Square junction
      still shows dashes in the box and broken crosswalk bars (overlapping roads drawing at once).
    - [x] Street trees stood in the outer lanes (user, 2026-12-02): not the road widths (sidewalks measured
      against the buildings are even on both sides: 4.95 m on side streets, 6.35 m on avenues, like the real
      15 ft / 20 ft), but the trees: the Tree Census's lat/lon are NAD83, 1.8 m south of the footprints' and
      centrelines' geometry. Trees were 0.8 m inside one roadbed edge and 2.2 m behind the other; now 0.7-0.8 m
      behind both (tree pits). `city_streets.TREE_DATUM_SHIFT`; the archive's 62,427 street trees moved by it
      (the city caches are not on the dev PC). Trees still inside a roadbed (11%, mostly < 0.5 m) are on
      streets whose surveyed width is off: Broadway through the Times Square plazas, Riverside Drive's service
      roads.
    - [x] **Curbs stitched to the ground (2026-12-02; user: sidewalks covered by the outer terrain):** the
      curb was a mesh laid on the ground at a guessed height (the higher of the ground behind it and 3 m out)
      with an apron over the carve's 4 m ramp and a buried back, the ground free to rise over it. Now
      (`RoadCurbs::stitch`, on; `stitchBand` 0.5 m) each chunk's runs of curb segments are footprints cut
      from the ground: from the face's foot at the roadbed to the top's back edge, the ground ramping over
      the band to meet both exactly (TerrainMeshStamp's stitcher; `MakeTerrainStampCut` builds a cut from any
      border). The ground fills the footprint itself (`FillTerrainStampInteriors`: a slope inside the curb,
      clipped to each tile's square, taking in the strip's points so no T-junction is left), so it stays
      closed where curbs are not drawn (past 120 m). Done in the distant quadtree's near leaves (the ground
      loaded cells show while distant terrain is on): RoadCurbs gives each cell's cuts to the manager
      (`TerrainManager::SetNearStitchCuts`), a leaf stitches those of its cell and the eight around it, and
      a cell whose cuts change builds its leaves again. The stitched curb has no apron and no buried back.
      `ENGINE_NEAR_STITCH=0|nofill` for A/B. Fixed on the way: curbs used `blockout_concrete.material`, a
      curtain-wall facade texture since the building materials (window frames on the curbs); they have
      `curb_concrete.material` now (Concrete031 at 1.2 m, `building_materials.py`). Checked: road test
      Crossroads and City street views against stitch off (the face stands up from the roadbed, the top
      meets the grass), Crossroads and City aerials (no slits past the curbs' view distance).
      `MeshStampTests` "stitched curb strip across two tiles": one closed sheet, no doubled fill.
      Not yet: in the city (`manhattan_blockout`, on the target machine); with distant terrain off (the
      cells' own chunks are not stitched); a leaf at the edge of the loaded cells beside a coarser,
      unstitched tile may leave a T-junction along their seam; leaf build cost not measured.
    - [x] **Sidewalks paved (2026-12-02):** the concrete paint layer (sidewalks, plazas, paved lots in the
      city's paint) was a flat 0.34 grey with a mossy lush tint, which read as green-grey ground. It is now
      square concrete flags: `terrain_concrete.material` on ambientCG PavingStones112 (CC0;
      `Textures/Terrain/PBR/PavingStones112`, 2K: colour, normal, AO, displacement for the height blend),
      7.6 m a repeat (five 5 ft NYC flags), written by `city_streets.write_materials()`. New terrain layer
      setting `Material::terrainRegularTiling` (bit 27 of the layer's packed tint word): the layer skips the
      hex tiling, the per-position offset and the turned second sample that hide other layers' repeats, so
      the joints run straight on the world's axes, which in the city frame are the street grid's. Road test:
      the City excerpt's blocks are paved (as in the city's paint). Checked: City street (flags along the
      curb) and City aerial (a regular grid along the streets). Not yet seen in the city itself; the joints
      do not line up with curb lines or building faces (the grid starts at the world origin); weeds (the
      lushness plane) still tint the flags mossy near parks and curbs.
    - [x] **Sidewalks part of the road (2026-12-02; user: "why do sidewalks cover so much area instead of being
      part of the road path?"):** the concrete paint covered every block's whole interior (all ground that is
      not roadbed, park, water or soil), and the road test's excerpt painted its whole box. Now a road's W
      lanes at either edge of its lanes are its sidewalks: `Road::sidewalkLayer` (-1 off) paints them past
      the curb, per pixel like the roadbed (`TerrainTrail::sidewalkLeft/Right/Layer`; GPU: widths in
      centimetres in the segment's third texel's w, the layer + 1 above bit 12 of the packed layer word;
      Object.hlsl TerrainTrailSample, CPU twin Evaluate, grass keeps off them through Share). They end
      where any roadbed or junction fill begins, so they wrap junction corners and stop at crossings; on a
      side with a sidewalk the roadbed's soft edge stops at the curb. `tools/city_sidewalks.py` measures each
      city road's sides (curb to the nearest building box, median every 8 m; 15 ft / 20 ft where no
      building is near; none for highways, ramps, tunnel and bridge approaches and Central Park's drives,
      by name until `--roads-only` turns their curbs off) and writes them into the scene (4,226 of 4,612
      roads; median 4.6 m, 10-90 % 3.9-6.6 m); `city_streets.py` runs it after writing the roads. Road
      test: the excerpt's roads carry their sidewalks, its painted box is gone. Test: RoadSystemTests
      `TestSidewalks`. Not yet: the city's paint still paves block interiors (lots and plazas; buildings
      cover most of it); editor presets have no W lanes; endLanes' sidewalks are the start's (no morph).
    - [x] **Road kit (2026-12-02; user: a kit system along road paths, portions replicated and dragged like the
      building entrance, for intersections and signage; "a no sidewalk kit section"):** `RoadKit` component
      (Components/Terrain) beside a road's `Road`, its settings saved with the scene: sections (stretches,
      metres along the path, where a side's sidewalk is none or another width; `TerrainTrail::sidewalkSpans`,
      segments split at their ends), rows (an item every N m, skipping junctions), single items (distance,
      side, offset, yaw) and a junction rule set (where the road meets a junction: traffic signals on the
      approaches, stop signs, name signs at the corners). Items stand on the sidewalk by their anchor (curb
      or building line), face the road, and draw instanced through `InstancedPartDraws` (now shared with
      BuildingAssembly: shared prefab parts in a running scene, runtime objects in the editor). It finds its
      road through `TerrainTrailSource` (TerrainTrail implements it) and the junctions through the network's
      stations (`TerrainManager::GetTrailIndex`); rebuilt when its settings, the network or the field change
      (one cheap signature a frame). Kit: `tools/road_kit.py` writes `Assets/Roads/Kit/road_kit.json` and
      blockout props (street light, traffic signal, stop sign, name sign, hydrant, litter basket, bus stop
      sign). Scene View road kit tool (K): markers for every placed item and section, drag items (they
      change side when the mouse crosses the road) and section ends along the road, place kit items and
      no-sidewalk sections from the palette, Delete removes. City: `city_sidewalks.py` gives highways, ramps,
      approaches and park drives standard W lanes and a full-length no-sidewalk section (386 roads) instead of
      leaving the lanes out. Road test: the City excerpt's roads carry street lights, hydrants and signalized
      junctions. Tests: RoadSystemTests `TestRoadKit` (spans, rows, items, junction rules, facing, round
      trip). Not yet: the tool tried by hand; kits on the city's other roads (cost unmeasured); props are
      blockout geometry; junction items do not yet know the junction's other roads (names, one-way rules).
    - [x] **Combining roads into one (2026-12-02; user: "path intersections seamless, combining two paths to
      create a 4 way intersection"):** roads that cross already make one junction; roads that only met
      stayed two (two T roads across a street, a street drawn in pieces with a seam at each joint). Now
      dropping a road's end on another road's end in the path tool joins them (`RoadTool::FindEndJoin`,
      `JoinRoads`): the other road's points continue this path (the shared point once) and the other road
      goes, so paint, curbs and sidewalks run through, and two T roads across a street become one road
      crossing it, a single 4-way junction. Only roads with the same lanes, end lanes and curve type and no
      road kit of their own join (else a note says why); an end that was already there when the drag began
      (moving with a junction node) is not joined. One undo step. Test: RoadSystemTests `TestJoinRoads`. Not
      yet: tried by hand; merging two roads' kits (offsetting the second's distances).
    - [x] **The city's street pieces joined (2026-12-02):** `tools/city_join_roads.py`. Every one of the
      2,805 same-street joints was a lane change (city_streets.py splits a street where the centreline
      data's attributes change), mostly noise (a block of "one 6 m lane" where the lane count was missing).
      Chains of one street's pieces meeting end to end (the only two ends of that street there, the same
      one-way sense, curbs and kit state) are walked in one direction (pieces drawn the other way reversed,
      lanes too), split where the roadbed width leaves the run's median by more than 20 % (real changes stay
      joints), and each run becomes one Road with the layout covering most of its length: 4,612 roads to
      2,987 (2,370 pieces in 745 runs), every joint continuous. Sidewalks measured again (median 4.6 m) and
      no-sidewalk kits rewritten to the new lengths (345). city_streets.py runs it after writing the roads.
      Fixed on the way: the editor join compared lanes as drawn, so a one-way piece drawn the other way
      would have joined with its traffic reversed; it now compares against `ReverseRoadSpec` (RoadProfile.h).
      Road test excerpt: 21 roads to 12. Not yet: real lane changes inside a joined run are evened out (a
      road whose lanes change along it, with a taper, would keep them); not yet seen in the city itself.
    - [x] **Road kits on the city's streets (2026-12-02):** `tools/city_road_kits.py` (city_join_roads.py runs it
      after the sidewalks) puts a RoadKit on every road: streets with sidewalks get street lights both sides
      every 30 m, a hydrant every 120 m on the right and the "Signalized" rule (2,132 roads; "Names only" on
      roadbeds under 7 m: 510); highways, ramps, approaches and park drives keep their no-sidewalk section
      and get lights every 45 m only (345). It owns the rows and rule set (rewritten every run) and keeps
      sections and hand-placed items. About 59,000 lights, 6,000 hydrants and 13,000 junction items over
      955 km of road, instanced, each item kind drawn to its `viewDistance` (road_kit.json: lights 600 m,
      signals 400 m, signs 250 m, small items 150 m; per instance on the GPU, `InstancedPartDraws::Part::
      cullDistance`). To keep thousands of kits cheap: a kit waits for the trail network to settle (0.4 s
      without a change) before laying out again and rebuilds only when its own road, sidewalks or junctions
      changed (content signature; `TerrainTrailNetwork::StationRange`, `GetTrailIndex` from a map built with
      the network); SceneFramePreparation spends at most ~2 ms a frame on rebuilds. Road test: the excerpt
      copies the city's kit rows and rules. Not yet: seen in the city (load time of 2,987 kits' layouts and
      the frame cost: measure on the target machine); rule sets by the crossing road (stop signs on minor
      streets, names on the signs); a join (city_join_roads.py) drops hand-placed items on joined pieces.
    - [ ] Asphalt's lush tint was the weeds near parks (city_streets.py part 7); road paint is exempt from
      lushness now, so weeds on roads need their own patches.
    - [ ] Stepped shadow cascades still re-snap their texel grid every 1/8 of their range (finer since the
      4096 sun map); check by eye while walking. Far cascade 250 m-2 km at ~2 m texels.
    - [ ] Remaining > 33 ms frames (~40 per 3.3 km on the Midtown loop) show no stage spike; several come
      in pairs 10 frames apart (a periodic task, or driver work outside the timed stages: PSO compiles,
      uploads).
    - [ ] Box facades are one texture per tone and do not line up with box edges or floors; a per-building
      tint or texture offset would vary them.
    - [ ] Benchmarks: `--route` moves by time, so runs at different frame rates cover different distances;
      compare by camera position (fly.py prints the end position).
  - [x] **Engine-side assembler (2026-12-02):** `BuildingAssembly` component (kit, frontage, depth, floors,
    seed, ground bays, podium/setback, extra, option per role or by seed, per-bay overrides), laid out live by
    `AssembleBuilding` (port of building_kit.py's `assemble` / `assemble_tower`) and drawn instanced: one
    draw per module mesh and distance level plus glass, shared across buildings (SharedPrefabParts) in a
    running scene. `kit.json` lists the shared props and slot names. Road test "Assembled row" (Kit row's
    south side, 8 buildings). Test: `BuildingAssemblyTests`. See `.md/buildings_notes.md` 4.
  - [ ] BuildingAssembly follow-ups: try the inspector by hand (kit, options, bay overrides, undo, save and
    reload, moving a building, picking it in the Scene View: its draws are runtime objects under it); footprints
    are rectangles (the real footprint's edges as faces next); colliders (none yet); a running
    building that moves keeps its shared draws where they were until its settings change.
  - [x] **Scene View building tool (2026-12-02):** `SceneBuildingTool` (Engine/Editor/.../Scene): with a
    BuildingAssembly selected, B or "Edit building" turns it on. Bays facing the camera are outlined (changed
    orange, removed red); hover shows face, column, floor and module; click selects a bay (Shift its column,
    Ctrl its floor; the palette's Apply to: bay, column, floor, face); the palette at the right gives the
    selection any module of the kit, Kit's module (clears the override), Remove, and on the front's ground
    floor "Put the entrance here" (`BuildingAssembly::entranceColumn`, which the fire escape and lamps follow);
    Delete removes the selected bays (not the building). Each change is one undo step. Clicking an assembled
    building's draw objects selects the building. Bays carry their extent (`BuildingModulePlacement::size`).
    Tests: BuildingAssemblyTests (bay extents, entrance column). Editor builds; not yet tried by hand.
  - [x] **Building tool: overlays, entrance drag, hidden bays (2026-12-02):** bay overlays
    (`BuildingAssembly::bayOverlays`: face, column, floor, name) from each kit's `overlayChoices` in kit.json
    (fire escape where the kit has one; awning, sign board, scaffolding on masonry kits; wall lamp on all),
    fitted to the bay (authored size scaled to the bay, hung from its top or standing on its bottom, offset);
    they stay when the bay's module is removed. Palette "Overlays" checkboxes for the selection's scope;
    the inspector lists them. New props `Props/Street/awning.mesh`, `sign_board.mesh`. Dragging the entrance
    bay along the ground floor moves `entranceColumn` (one undo step; the drop clears an override on the new
    bay). Bays are not hovered where another object is in front (async hover pick). Road test: awnings and a
    sign board on the Assembled row's second tenement. Tests: BuildingAssemblyTests (overlay fit, kept on a
    removed bay, round trip). Editor builds; not yet tried by hand.
  - [ ] Building tool follow-ups: outlines are still drawn on hidden bays (only hover and click respect
    what is in front); a kit's own overlay rule (the generated fire escapes) cannot be switched off per bay.
  - [ ] Next: the piece plan's steps 5-7 ("Buildings: pieces, outlines and hollow shells" below; 1-4 done
    2026-12-02: outline buildings, interiors, the records' buildings on their real outlines); then the
    other seven kits, colour variants per area palette, a lean static vertex (wall textures are in: CC0
    sets in world space, 2026-12-02).
- [x] **7. Fake interiors:** an interior-mapping material (a room drawn behind each window pane with
  parallax, no geometry) with lit and dark variants (gutted and burned ones later, with the setting), for every
  building that cannot be entered. Done 2026-12-01: `Assets/Shaders/BuildingInterior.hlsl` and Material |
  Interior properties; every kit's vision glass is its own part with room uvs; dark/blurry preset on the
  kits (the city's), lit preset beside it (.md/buildings_notes.md "Fake interiors"). Left: blockout
  (non-kit) buildings have no glass parts yet; a night switch (lit share by time of day).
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
- [x] **10a. Terrain detail and mesh stamps (engine, 2026-11-30):**
  - `TerrainVolumeEdit` gains `detail` (1, 2 or 4), a detail-only mark (finer sampling, ground unchanged) and a
    `Mesh` shape: any closed mesh stamped as rock or carved, turned by yaw and scaled per axis, from a signed
    distance baked once per mesh (`TerrainMeshDistance`: 48 samples along the longest side, exact within 8
    cells of the surface, clamped beyond, inside/outside by ray crossings). `.volumeedit` lines
    `add|subtract|detail <shape> ... [detail N]` and `mesh "path" x y z yaw sx sy sz blend`; scene saves add
    detail, flags and mesh path only when set, so other edits save as before.
  - `VolumeTerrain::detailDistance` (48 m; `TerrainManager::volumeDetailDistance` in the inspector): level-0
    chunks an edit with detail 2 or 4 reaches are meshed from a lattice that many times finer, sampled from
    the same density the volume was built from (`TerrainDensityField`, shared height preparation, edits
    padded by two samples so it matches the volume wherever a crossing reads it: worst 1.6 mm). Samples on
    the coarse lattice are the volume's own, so neighbouring chunks' vertices come out exactly as they
    compute them; the detail chunk owns every edge it shares with coarser chunks (`SurfaceNetsSeams::finer`).
    A volume asks for detail only after its chunks have shown (new cells and rebuilt ones appear at once).
  - Editor: volume tools get a Detail option (1x/2x/4x); new tools Detail (mark) and Mesh stamp (mesh,
    scale, sink, carve; one per click, turned by the brush rotation); a brush's Volume section (detail,
    stamp mesh, scale, sink, carve) sets them and is edited in the brush inspector.
  - Fixed on the way: a standalone Terrain with its own saved VolumeTerrain got a second, empty one at
    load (`Terrain::EnsureVolume` ran before the saved one existed), and both drew.
  - Checked on `.local/detail/detail_test.scene` (tools/build_stamp_test_scene.py --volume with
    `.local/detail/edits.volumeedit`): 15 cm curb and slab, 50 cm steps, a turned stretched cube mesh and a
    manhole rim/recess from the cylinder mesh at detail 4 and detail 1. Detail 1 at 1 m sampling shows none
    of them (or a soft mound); detail 4 shows sharp steps and edges. `ENGINE_VOLUME_TERRAIN_CHECK`: one
    closed sheet (0 holes, 0 doubled, 0 open edges inside). Tests: `.local/tests/VolumeDetailTests.cpp`;
    TerrainVolume, TerrainField, TerrainEditingTools and PlacementStretch tests pass.
- [ ] **10b. Detail follow-ups:**
  - Distant terrain on (`TerrainManager` far quadtree): loaded cells are collision-only and the quadtree
    draws them, so detail does not show there yet. Needs the hand-over to let a cell with detail near the
    camera draw its own chunks (the quadtree already leaves out a cell whose volume shows).
  - [x] Meshing cost (2026-11-30, branch `city-10c-grass-detail`): a 4x chunk walked ~2 million fine cells
    (0.8-1.6 s on a worker, measured on a chunk with a 16 m wall). Now only the shell near the surface is
    visited (`SurfaceNetsSeams::shellOnly`, on for detail chunks): the fine samples are sorted into 4^3
    bricks (all rock, all air, mixed) and each 4^3 group of cells is skipped when every sample it can read
    lies in bricks of one kind (its corners; near a face toward a coarser block, that block's cell and the
    lattice it interpolates: 2c + stride samples around, c the coarsest stride there). The mesh is the full
    walk's bit for bit, seams included. `.local/tests/VolumeDetailTests.cpp` (128 m cell, 16 m wall turned 25 degrees and a mound, at
    detail 4, single thread, Release): level-0 neighbours 506 -> 110 ms (fill 30 + mesh 475 -> 79 ms),
    mixed neighbours (levels 1-2, a detail and a missing one) 591 -> 158 ms, 2x chunks 82 -> 30 ms; same
    triangles and vertices in every case. The fill (30-70 ms) is now a third to a half of what is left.
  - Resolution: 4x under a TerrainManager (2 m samples) is 0.5 m, still too coarse for a 15 cm curb
    (curbs stay box placements, stage 3). An 8x option would reach 0.25 m at ~8x the cost.
  - A standalone cell's outer ring of chunks is held at the distant level (`BordersDistant`), so detail
    never reaches its edges; harmless under a TerrainManager with loaded neighbours.
  - Mesh stamps need closed meshes; a 3 cm lip (manhole lid) is below 0.25 m sampling and shows only as a
    soft rim.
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
  - [x] **Merged mesh stamps (2026-11-30): steps 1 and 3, most of 4, the brush part of 5.**
    `TerrainVolumeEdit::stitch` / `band` / `materialPath` (`.volumeedit` `stitch B material "path"`, scene
    JSON entries 14-15); `TerrainMeshStamp.h/.cpp`: border from the mesh's largest open-edge loop (a closed
    mesh: its convex outline, strip at the terrain's height), kept where it runs straight down (curb faces
    at a piece's end; one triangle closes each); footprint = border mitred out by the band (at least 2 cm).
    Every chunk mesh (all levels, detail chunks too) is cut in one pass by all stamps reaching it, only along
    the parts of footprint edges that cross it (footprint corners become fan vertices first), so chunks and
    triangles sharing an edge split it at the same points; strips run from the cut to the border, taking the
    terrain vertex's normal (the stamp's leaned at curbs and painted rock); overlapping footprints act as
    their union, and the gap where two stamps' strips meet is fanned closed. Cut and strip vertices do not
    geomorph. Open meshes leave the density alone. `VolumeTerrain` draws each stamp its cell owns as a
    runtime object (its mesh, its material or the `.material` beside the mesh, a static mesh collider).
    Editor: Mesh stamp tool Merge / Band options, brush Volume section Merge into terrain / Join band /
    Stamp material. Checked: `.local/tests/MeshStampTests.cpp` (one closed, upward sheet across two chunks;
    nothing left inside a border; strips cover the whole border incl. curb steps; crossing pieces leave no
    hole; file round trip) and captures of `.local/stitch/stitch_test.scene` (two 12 m curb pieces raised
    0.3 m, from `MeshStampTests --write-road`).
  - [ ] Not yet: placements as a terrain object layer with streaming (step 2: stamps are volume edits, so each
    is one object); modular pieces joined by a true outline union (crossing pieces are patched, not exact);
    stamps under the distant quadtree (with distant terrain on, the cell's chunks are collision-only, so
    stamps draw over uncut ground there); the stroke-laid Road brush and street generator (5); the
    footprint cuts everything within
    a few metres of the stamp's height, walls included (a piece's band reaching a cliff foot cuts a hole).
    Editor round trip (place, undo, save, reload) not yet tried by hand.
  Limits: footprints are outlines seen from above, so only stamps without overhangs stitch (roads, slabs,
  plazas, rail beds); cliffs and overhangs stay volume edits.
  Still needed from 10b for the rest of the terrain near the player: faster detail meshing (done: ~0.1-0.16 s
  a 4x chunk on one thread, see 10b), the distant-terrain hand-over, and simplifying detail chunks
  (error-limited edge collapse, chunk-face vertices fixed) so flat detail ground also stays low in triangles.
- [ ] **11. Landmarks:** hand-modelled hero buildings for the top 20-50 icons (Empire State, Chrysler,
  Flatiron, One WTC, Grand Central and the like), using LOD2 roofs and LiDAR; the other landmark lots use
  their kit with special pieces.
- [ ] **12. Play:** walkable collision, navigation, player start and routes.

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
- [x] 1. Kit pieces with thickness (2026-12-02): every wall cell (wall_with_openings: bays, plain walls,
  ground pieces) has an inside face (plaster, `PLASTER`; kept at LOD1, left out at LOD2), so the shells
  are hollow with real openings (reveals through the wall). New roles in all six kits (kit.json
  "modules", sizes in "pieces": wall thickness, crown depth, pier half-width): `corner.outer` (a pier
  centred on the corner: stone quoins, a brownstone pier, a cast-iron pilaster, the towers' corner
  column), `corner.inner` (a unit plaster block the assembler shears onto the gap two walls leave behind
  an inward corner), `crown.corner` (a unit cornice cap sheared onto the wedge two cornices leave open at
  an outward corner). Found while drawing them: two walls ending at an outward corner close by themselves
  at any angle (their outside faces meet along the edge), so outward corners need only dressing; inward
  ones need the filler. Checked: road test "Piece test (L tenement)", placed by hand as step 2 will
  (views "Piece test outside", "Piece test inside": corners closed outside, a hollow plaster shell with
  window openings inside, the inward corner closed). Left for later: the acute nose (wedges under ~60
  degrees), plaster on the inside half of reveals, the towers' curtain walls have no inside face (their
  glass is the wall: double-sided clear glass with the interior option, step 3).
- [x] 2. Outline assembler in C++ (2026-12-02): `BuildingAssemblySpec::tiers` / `BuildingAssembly::tiers`
  (`BuildingTier`: from floor, outline in the building frame, edge kinds street/rear/party, courts as
  holes; saved as "tiers"). With tiers the assembler walks every edge (`AssembleOutline`): whole bays
  stretched (masonry 0.85-1.15, the rest plain wall at both ends; towers' curtain blocks stretched), street
  edges the full kit (the entrance on tier 0's edge 0, the kit's ground bays, cornice), rear edges windows
  and a plain parapet, party walls blind; outward corners a pier and (street or tower) a crown cap,
  inward corners the filler, both sheared onto the corner's angle (`BuildingModulePlacement::hasMatrix`);
  the crown cap is the parallelogram from where the two crowns' fronts meet, holding the open kite at any
  angle; roofs are a unit triangle piece (`roof_tri`, roof on top, the top floor's ceiling under it)
  mapped onto the outline's triangles (`TriangulateBuildingOutline`: ear clipping, courts bridged in);
  roof props at random points of the roof; tiers stack (a tier's walls start at its first floor; lower
  tiers' crowns: cornice or the towers' parapet). `CleanBuildingOutline` drops repeated and straight-
  through points and turns an outline given the other way (edge 0 kept). Faces are tier x 100 + edge
  (`BuildingTierFaces`), so bay overrides, overlays and the building tool (B: "Edge n") work on outlines.
  Without tiers a building is the rectangle as before (not converted: the rectangle path keeps its
  tested Python-matching layout; unifying waits for step 7). Tests (BuildingAssemblyTests, tenement and
  tower kit): rectangle, L, U, wedge, angled, courtyard, a reversed outline with repeated and straight
  points: every edge covered exactly on the ground floor, piers and caps on outward corners with the caps
  holding the cornice gap, fillers on inward corners holding both walls' inside ends, matrices not
  mirrored, roof area = outline less courts; front, overrides and overlays by edge; a setback tower with
  an L upper tier; tiers through save and load. Road test "Outline street" (L, U, wedge, courtyard,
  setback tower; views "Outline street", "... south", "... L inside", "... courtyard", "... wedge tip",
  "... U", "... tower") replaces step 1's hand-placed L. Left: the acute nose (a wedge tip's ground
  plinth pokes past the corner), jog simplification (step 4, Python side).
- [x] 3. Interior options "Floors" and "Floors + core" (2026-12-02): `BuildingAssembly::interior` (0 shell,
  1 floors, 2 floors and core; outline buildings). Floors: the outline moved in to the walls' inside faces
  (`InsetBuildingOutline`, mitred, sharp corners clipped), less the courts and the core's shaft,
  triangulated and covered with `floor_tri` (a floor on top, a ceiling under, 0.25 m) at every floor line;
  floor 0 just over the ground, a tier's first floor a thin finish on the roof under it. Core: `core.stair`
  per floor (a shaft with a doorway, switchback stairs: front landing, left flight to the back landing at
  half height, right flight on up), `core.top` on its last floor (a floor, no stairs); size per kit
  ("pieces" "core": 2.6 x 5.6 m masonry, 7 x 9 m towers); placed on a half-metre grid in the front edge's
  frame where it fits (0.3 m clear of the walls and courts) nearest the middle of the plan, door to the
  front, up through every tier it still fits in. Clear glass: `glass_<name>_clear.material` (blend, 22 %)
  on the glass parts of buildings with an interior (kit "clearGlassMaterial"). Colliders: in a running
  scene, one static triangle mesh per building with an interior (a runtime child: the shell's pieces at
  their last distance level, floors, core and roof in full; road test: 5-13k triangles a building).
  Fixed on the way: a masonry tier under a setback has its roof at its top floor line (it poked into the
  tier above); floor and roof triangles were wall-textured (masked now). Tests: insets (square, court,
  wedge exact), slab area per floor with and without the shaft, a sampled tower floor covered exactly
  once and never over the shaft, the core inside the walls and facing the front, the core through tiers,
  too small for a core, interior through save and load. Road test: L, wedge and setback tower with floors
  and core, U with floors (views "Outline L inside", "... upstairs", "... through windows", "Outline tower
  lobby"). Not checked: climbing the 0.18 m steps in play (no character step height in the engine);
  light wedges on the tower lobby's ceiling at the core's top look like shadow-map artifacts (the slab
  is exact).
- [x] 4. Real outlines in city_assembly.py (2026-12-02): each footprint part, tallest buildings first, less
  what taller ones cover (a part over 30 % under them is dropped; a cut keeping under 70 % stays whole),
  simplified (`simplify_ring`: jogs under 1 m merged by the point whose removal changes the area least,
  points turning under 4 degrees dropped; light wells under 15 m2 or 2 m wide roofed over, the rest
  courts; a simplification that breaks the polygon falls back to a coarser one without courts). Edge
  kinds: party where another building covers over 35 % of a 1.5 m strip out from the edge, street where
  a street centreline lies within 45 m out in front with nothing built between, else rear; the front
  (edge 0, the entrance) is the longest street edge, else the rear edge nearest a street. The building
  frame starts at the front edge (origin, yaw), tiers written by road_test_scene.write_tiers. No fill
  rule: only institutional, industrial and special buildings, under 7 m, and parts under 50 m2 or 4 m
  wide stay boxes. City excerpt (Times Square): 57 assembled (was 47 rectangles), 6 boxes (was 25), 26
  not rectangles; 154 street, 76 rear, 135 party edges; outlines within 0.3 % of the footprints'
  area (symmetric difference), no edge under 1 m, one corner under 60 degrees. Checked: "City buildings
  aerial", "City street". Test street of shapes: the road test's "Outline street" (step 2). Left: the
  records have one roof height a building, so no tiers yet (setbacks need the 3D model or LiDAR roofs);
  the "City aerial" camera now stands inside a tower (buildings fill their lots).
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

- [x] **Phases 1-2 (2026-12-01):** data model and road paint.
  - `RoadProfile.h`: lanes as a spec, left to right along the path (`P2.4 T3.3< T3.3> P2.4`: T travel, P parking,
    B bike, M median, S shoulder, W sidewalk; > < traffic direction; separators | : || - override the line), and
    the lines it paints by NYC practice (dashed white within a direction, double yellow between, solid white by
    bike lanes and shoulders, yellow along medians, none by parking).
  - `Road` script (a `TerrainTrail` subclass; `lanes`, `endLanes` to morph widths and line offsets along the
    road, `softEdge`, crosswalks, stop lines, line width, dash and gap, wear). The trail's width comes from the
    lanes; a bad spec reports (`GetProfileError`) and draws a plain trail.
  - `TerrainTrailNetwork`: per-segment widths, roads cut into 24 m segments, arc length along each road, and
    junction stations (`FindStations`): crossings, ends on another road, three or more ends meeting; two ends
    meeting (a bend or a road in two pieces) are none. Each segment keeps its two nearest stations. Ties inside
    neighbouring cores now go to the nearest segment (road space was wrong without it). GPU layout: four texels
    per segment, road records and stations after them.
  - `Object.hlsl` `TerrainTrailRoadPaint` (CPU twin `TerrainRoadPaint`): lines, dashes by arc length,
    crosswalk bars past the crossing road's curb, stop lines across the approaching lanes, wear by noise,
    antialiased over the pixel footprint (thin lines widen and fade far away). Near cells only (far tiles: the
    road's colour).
  - City: `city_streets.py` writes the streets as 4,612 Roads, one per run of each street with one lane layout
    (centreline width, travel and parking lanes, direction; one-way runs vote their direction), wear 0.35.
  - Test scene `Scenes/Roads/road_test.scene` (`tools/road_test_scene.py`): crossroads, T, boulevard with bike
    lanes and median, curve with morph, bend, worn street, acute Y, a path crossing a road; a camera per case
    ("Crossroads view" ...). `RoadSystemTests` (profiles, stations, paint, morph, the script; a 212-road grid
    builds in 32 ms).
  - Checked: captures of every test view; Times Square from 30 m and at street level.
  - Open: a grey patch in the test scene's north-west (all grass in the paint; not the cache); the city's
    crosswalks look broken at wear 0.35 (tune); far tiles draw no markings.
- [x] **Phase 3 in the test scene (2026-12-01; user: "can the road side blocks be tubes and fully connected?"):**
  `RoadCurbs.h`: `BuildRoadCurbLines` turns the trail network into connected curb lines: each road side along its
  roadbed edge (a point every 4 m), stopping at junctions, where neighbouring arms join with a 3 m arc tangent to
  both edges; arms 170 degrees or more apart (the far side of a T, the outside of a bend or Y) join straight; road
  ends meeting end to end are nodes too (bends). Pieces chain into one line each. The `RoadCurbs` component (on
  the terrain object) sweeps a profile along them (face from 0.12 m below the roadbed to 2 cm over the sidewalk, a
  top apron over the carve's soft edge, a buried back), concrete, with a mesh collider, built per terrain cell as
  cells load (8 a frame), mitred at every point so cells join without seams. Its height is the higher of the
  ground just behind it and 3 m out: the 4 m height grid and the 2 m volume mesh smear the 15 cm carve outward,
  and the first build sat 5-9 cm under the grass.
  - Test scene: every road has curbs (`RoadCurbs` on "Road test terrain"); the roads moved onto the map (cells
    -2..2 cover -256..384 m; ends off it had held whole cells back). `RoadSystemTests` checks the lines (no curb
    inside a roadbed, the corner arc, straight through the T's far side, the bend joined).
  - [x] **City (2026-12-01):** `city_streets.py` and `build_city_blockout.py` put a `RoadCurbs` on "Manhattan
    terrain" (`add_curbs`) and drop the 185,511 curb boxes (the "Streetscape" layer, now `RETIRED_LAYERS`: removed
    from the object archive, 8.9 -> 3.4 MiB, and the layer settings). Node clustering and piece chaining use point
    grids (a 212-road grid: 2,613 curb lines, 457k points, 64 ms; every inner block a closed loop). Checked:
    7th Avenue at street level and from 30 m (continuous curbs, rounded corners), the Central Park spot where the
    boxes stood as white walls along the sunken transverse (gone).
  - [x] **Junction fixes and dead ends (2026-12-01):** `BuildRoadCurbLines`:
    - Junction nodes whose areas overlap (closer than their widest arms' half-widths added, at most 32 m) merge
      into one; each road keeps its outermost arm each way, and its edges between are inside the junction. A
      corner whose two edges meet inside a third road of the junction (a shallow crossing: the boundary runs
      along that road's edge) becomes two corners round that road's facing edge, joined along it.
    - The Y notch: a corner's tangent point behind its arm's start (an obtuse corner) was clamped to the start.
      Negative distances are kept, and each road side is cut between its two stops at the node (the tangent
      points on the arm before and after it) instead of per arm.
    - Free road ends (no junction, no other road end) get a half circle round the roadbed's rounded end
      (`RoadCurbs::capEnds`, on by default), so a road's two sides join into one closed line.
    - Test scene: "Seventh", "Broadway" (18 degrees off, crossing 12 m north of "Cross street") with the
      "Shallow crossing" and "Dead end" views. `RoadSystemTests`: the shallow crossing, the Y and a dead end
      (no curb point inside a roadbed; `ROAD_CURB_DUMP=<folder>` writes roads and curbs as text), the bend
      closed with caps and open without; the 212-road grid all closed (2,190 lines, 472k points, ~110 ms).
    - Checked: captures of the Shallow crossing, Dead end and Y branch views (continuous curbs, rounded corners
      and wedge islands, no notch, the cap on the roadbed's end). City roads offline (`ROAD_CITY_ROADS=<file>`,
      the scene's 4,612 Roads exported as `lanes|x z ...` lines): 12,369 stations, network 82 ms, curbs 6,130
      lines (1,339 closed), 578k points in 179 ms.
  - [x] **City excerpt in the road test scene (2026-12-01; user: the city scene stalls the dev PC):**
    `tools/road_test_scene.py` cuts the city scene's Roads out of a 230 x 600 m box at Times Square (Broadway and
    7th Avenue, 41st to 49th Street; `CITY_BOX`), clips them to it and lays them on flat ground in the west
    (`CITY_AT`), with their own lanes, end lanes and wear: 21 roads in a "City excerpt" group, views "City
    street" and "City aerial". The map grew to cells -4..4 (1,152 m) to hold it; only the cells near the
    camera stream, so it still starts in seconds. Verify city road changes here, not in the city scene.
    Checked: both views (curbs continuous round the real junctions).
  - [x] **Lines and crosswalks stopped ~30 m short of the city's junctions (2026-12-01):** the avenues are a
    Road per block, and two pieces meeting end to end with a slight bend counted as a shallow crossing:
    clearance = half-width over the clamped sine (0.3), ~25 m, so lines stopped and crosswalks lay far from the
    corners (an 80 m block kept ~18 m of lines). Road ends meeting within 30 degrees of in line now continue
    each other with no clearance (`FindStations`); the 7th Avenue stations' clearances went from 21-30 m to
    4.6-7.6 m (the cross streets). `RoadSystemTests` `TestPiecesContinue`; `ROAD_PROBE=x,z` with
    `ROAD_CITY_ROADS` prints the stations of a city road. Checked: City street and City aerial views.
  - [x] **Merged junction paint and broken city curb lines (2026-12-01):**
    - Paint: a road's stations whose painted zones overlap (clearance plus crosswalk and stop line) merge into
      one spanning them (`FindStations`; one at a road's end stays there), so a shallow crossing draws its
      crosswalks once, on the junction's outer edges. City: 12,369 stations to 11,699.
    - Curbs on the city's roads (`ROAD_CITY_ROADS`, then `ROAD_CURB_DUMP` plotted): 4,791 of 6,130 lines were
      open. A corner's arc ended on its arm's straight start direction while the edge piece follows the road's
      polyline, which bends within a corner's reach on many city pieces, so they missed the 3 cm join. Corners
      now end on the road's real edge point (`edgeAt`, shared with the edge pieces) when it lies within 12 m
      (beyond that a short road's clamped end drew spikes: 738 segments over 15 m without the limit, 36 with
      it). Two arms leaving the same way (overlapping roads) make no corner (it divided by zero: 3 NaN points).
      Now 3,836 lines, 2,367 closed (every block at Times Square); 1,469 open, mostly highways, ramps and roads
      overlapping roads (FDR, Harlem River Drive), whose junctions also grow small hooks.
    - Checked: Shallow crossing and City aerial views; `RoadSystemTests`.
  - [x] **No curbs on highways and ramps (2026-12-01):** `Road::curbs` (inspector, on by default; in the
    network signature): off, the road gets no curbs and makes no corner pieces, but stays a junction arm so other
    roads' curbs stop at its edges. `city_streets.py` turns it off for `rw_type` highway and ramp (runs now split
    by it) and gains `--roads-only` (street runs and the scene's road groups only: no paint, archive or trees);
    `road_test_scene.py` copies it into the city excerpt. Test: a street crossing a highway.
  - [ ] Run `tools/city_streets.py --roads-only` where the city caches are (`.local/city/lanes`, `ground.npz`:
    not on the dev PC) so the city scene's highways and ramps lose their curbs; then re-export the roads and
    count the open curb lines again (1,469 before).
  - [x] **Junction surfaces (phase 4, first part; 2026-12-01):** the ground inside each junction corner's curb
    arc is roadbed. `BuildRoadJunctionFills` (RoadCurbs.h, sharing the curb corner code) gives each corner the
    triangle from where the two road edges meet to the arc's tangent points, less the arc's circle; the network
    adds them as fill segments (`Segment::fill`, built by `TerrainTrailNetwork::Build(trails, junctionRadius)`
    after the stations, then binned again). They shade, carve and keep grass off as their road does (shader
    `TerrainTrailSample` and CPU `Evaluate` share the distance: triangle less circle), lose ties to the roads
    (markings stay) and carry no road record. The radius is the RoadCurbs' `cornerRadius`
    (`TerrainManager::SetRoadJunctionRadius`, 3 m without one), so fill and curb meet. One primitive per corner:
    a fan of arc triangles was 140,569 on the city roads, now 14,142; the fullest bin went 22 -> 27 entries
    (Object.hlsl reads 48). City network build 95 -> ~200-270 ms (the corners are computed twice, for the fills
    and the curbs). Tests: `TestJunctionFills` (corner roadbed, past the arc not, markings unchanged, carve, the
    GPU texels); `ROAD_SHARE_MAP=x0,z0,x1,z1,file.pgm` with `ROAD_CITY_ROADS` draws the CPU share and curbs.
    Fixed on the way: the GPU packing wrote the curb circle's centre before the station texels overwrote it.
    Checked: top-down crossroads and shallow crossing, Crossroads aerial, Y branch (gore filled to the arc).
  - [x] **Phase 5, editor road tools (2026-12-01):** a road is an ordinary object (SplinePath + Road), so
    the existing path tool places, inserts, drags and deletes its points and the network rebuilds junctions,
    paint, carve, fills and curbs live. New:
    - Create > Terrain > Road (Scene View and Hierarchy; `Engine/Editor/.../Scene/SceneRoadTool.h`): "Road N"
      on the scene's first Terrain Manager (SplinePath ground and Road terrain set), the first lane preset; in
      the Scene View the path tool starts on, so clicks on the ground place its points.
    - Lane presets: `Assets/Roads/road_presets.json` (two-way street, two-lane road, one-way street, one-way
      and two-way avenues, boulevard, alley, highway and ramp without curbs); the Road inspector's Preset
      combo sets lanes, end lanes and curbs (Custom when edited by hand) and shows a lane spec error.
    - Joining: a road's first and last points snap to another road's end within its half-width (at least
      3 m; the two continue each other), else onto its centre line within its half-width (a T junction); a
      cyan ring shows where a click or drag would snap; never to itself; Ctrl-insert does not snap.
    - Test: `RoadSystemTests` `TestEditorRoadTools` (compiles SceneRoadTool.cpp: creation, presets, snapping,
      the snapped T is a junction). Editor builds; not yet tried by hand in the editor (create, place points,
      preset, undo, save and reload).
  - [x] **Dragging a junction moves the joined road ends (2026-12-01):** when the path tool starts dragging a
    road's point, `RoadTool::FindAttachments` finds the other roads' ends joined to it: ends on the dragged
    point (within 5 cm: roads continuing each other, a node of several) move with it; ends on the road's
    centre line (within 10 cm: T junctions) keep their share of its length and follow the curve
    (`MoveAttachments`, same undo step). Snapping while dragging skips the attached roads (they pinned the
    drag to where it started). Test: `TestEditorRoadTools` (an end with a continuing road and a T road
    joined at its middle). Not yet tried by hand in the editor.
  - [ ] Phase 5 rest: a bake (the proposal's "bake writes the carve, paint and curb meshes": today the carve,
    paint and curbs are derived from the Roads at load, editable as Roads); preset thumbnails or a
    cross-section preview in the inspector; a T end follows its road's length share, so it slides when the
    road gets longer or shorter (keep its distance from the nearer end instead?).
  - Open from phase 4: gore areas as painted islands (chevrons) rather than plain asphalt; the network build
    computes the corners twice (fills, then curbs: share them); roads crossing at a grade (carve depths of
    neighbouring roads differ). Colliders added but not yet walked; curb cost
    unmeasured (captures were at the 60 fps cap). In the city data Broadway has no road south of 47th Street
    (Times Square plazas), so the gap reported there was not a shallow crossing.
  - [x] **Roads flickered at far distance, mostly near eye level** (user, 2026-12-01): the curbs, not the paint.
    Frame bursts from the test scene's Boulevard view (3.7 m, turning slowly) showed the far roads' curbs as
    bright dashes that changed every frame: a 15 cm face standing 2 cm over the sidewalk is under a pixel past
    ~120 m, and the coarser far terrain covers parts of it; with the `RoadCurbs` component removed they were all
    gone. `RoadCurbs` now builds each cell's curbs in `chunkSize` (32 m) pieces that dissolve out over
    `fadeWidth` (30 m) before `viewDistance` (120 m; 0 = any distance) with the mesh's runtime visibility, and
    are disabled past it, colliders included (nothing needs curb colliders that far yet; revisit for distant
    physics such as traffic). Checked: the same burst, the far dashes gone. `RoadSystemTests` checks the fade.
    Not flicker but seen on the way: at grazing angles far roads fade into the grass (the trail's share falls
    with the long axis of the pixel footprint, also for roads running along the view).
  - [x] **Directional footprint (2026-12-01):** `TerrainTrailSample` takes the pixel's ground derivatives and
    measures the footprint across each segment (on its normal); road paint filters bands across the road by the
    footprint across it and dashes, crosswalk depth and stop lines by the footprint along it
    (`TerrainTrailHit::spread`). Roads receding from an eye-level camera keep their asphalt further out; roads
    crossing the view still fade (a pixel there is mostly grass). Checked: Boulevard view burst while turning.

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
