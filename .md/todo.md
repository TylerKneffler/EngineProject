# Todo

## City scene: post-apocalyptic Manhattan (branch `city-scene`)

Goal: a playable, abandoned Manhattan built from open survey data rather than modelled by hand. It starts as a
blockout and is then dressed: ground, streets, facades, decay. The data gives the layout and scale; the
setting (ruin, overgrowth, flooding, haze) is authored on top.

### Requirements (measured 2026-11-30 from the downloaded data)

**Distances**

| What | Value | Consequence |
|---|---|---|
| Main island | 21.0 x 4.4 km bounding rectangle, long axis ~29 deg east of north; widest 3.8 km; 54.6 km2 | world must be at least 21 km on its long axis |
| Borough incl. Governors, Liberty, Ellis, Randalls, Roosevelt Islands | 36 land parts, 58.8 km2; north-aligned bounds 11.9 x 21.7 km; nothing farther than 12.2 km from the origin | float32 is fine (about 1 mm steps at 12 km); no origin rebasing needed |
| Backdrop shores (NJ across the Hudson ~1.3 km, Brooklyn/Queens across the East River 0.2-1.2 km) | about 15 x 25 km with backdrops | larger than the current 24.2 km terrain map on the long axis: grow the map (E=94 -> ~100) or rotate the world 29 deg to the street grid (then 5.3 x 21 km) |
| Longest sight lines | avenues and the rivers are open for 10-20 km; from the 472 m tallest roof the horizon is ~77 km | far clip >= 25 km (blockout uses 30 km); haze is the design lever that caps cost |
| Ground height | about 0-80 m (Inwood / Washington Heights highest) | fits the terrain's +-2048 m at 1/16 m |

Proposed detail rings (to validate by capture): **0-250 m** full detail (facades, props, rubble, colliders);
**250 m-1.5 km** textured blocks with roof features; **1.5-6 km** merged block meshes; **6-25 km** skyline
only (the 2,208 buildings over 60 m), the rest fogged out. A dust haze of ~4-8 km visibility suits the setting
and lets the far rings stay coarse.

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
- Streaming: the Buildings layer sits on a plain scene object, so all 76k placements load at start (1.9 s
  to scene start). Moving it onto TerrainManager cells comes with stage 2.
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
| Street trees (683,788 citywide) | 2015 Street Tree Census (NYC Open Data) | overgrowth seeds |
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
- [ ] **2. Ground:** terrain from the 1 ft DEM resampled to the 4 m terrain grid; building bases at their
  `ground_elevation`; river bed and seawalls; decide map growth or rotation (see distances).
- [ ] **3. Streets and parks (terrain paint from map data):** needs stage 2 (the island is a flat mesh
  today, not a terrain). A bake writes ordinary terrain paint, repaintable with the brushes afterwards; no
  runtime generation. See "Ground paint from map data" below.
  1. Base paint from NYC Land Cover 2017: canopy and grass/shrub to grass, bare soil to soil, roads to
     asphalt, other paved to concrete.
  2. Sharpen edges with the planimetrics: roadbed, sidewalk, medians, plazas, parking lots, parks.
  3. Park interiors from OpenStreetMap: paths, lawns, woods, water, ball fields (Central Park, riverside parks).
  4. Street trees (Street Tree Census, with species and trunk size) as placements in a terrain object layer.
  5. Curbs as mesh strips along the planimetric curb lines, placed as a kit piece in an object layer.
  6. Weeds in cracked asphalt near parks and along curbs through the lushness channel.
- [ ] **4. Building records and layer:** the "Buildings" layer exists (stage 1a) and its boxes can be
  selected, moved and stretched one by one in the editor. Still open: one record per building (BIN, footprint,
  roof height, ground elevation, floors, MapPLUTO class and year, style kit, damage state) linked to its
  boxes; streaming the placements themselves on TerrainManager cells (colliders already stream). The records drive what the near rings place (stage
  6). See "Buildings: layers, LOD and kits" below.
- [ ] **5. City LOD and streaming:** the three rings in the table below; merging unique building shells per
  block (TerrainManager's far blocks only merge copies of shared prefabs); a clean swap so a building's near
  version hides its copy in the merged tile; skyline-only beyond ~6 km; lean static vertex format (see engine
  requirements).
- [ ] **6. Facade kits:** the 10-12 style kits below, assembled onto each building's real footprint and
  height; per-building variation (brick or stone tint, cornice, shopfront type, window pattern); roof features
  (water tanks, bulkheads, AC units) on low-rise. Placed as instanced terrain object layers.
- [ ] **7. Fake interiors:** an interior-mapping material (a room drawn behind each window pane with
  parallax, no geometry) with lit, dark, gutted and burned variants, for every building that cannot be entered.
- [ ] **8. Enterable buildings:** "Extract building to prefab" (stage 9) removes a building from its tile and
  generates a shell with door and window openings, floor slabs and a stair/elevator core from its footprint
  and floor count, as editable prefab data. Loads within ~100-150 m in place of the tile copy. Mostly ground
  floors (shops, lobbies, subway entrances) plus a few hero buildings; upper floors use stage 7. First trial:
  one building on the Midtown loop.
- [ ] **9. Editor tools for buildings:** select one building in the scene (needs stage 4); "Extract
  building to prefab"; snapping kit pieces (walls, floors, stairs) to a building grid, then drawing rooms and
  walls; rename `tools/build_city_blockout.py` to `generate_city_blockout.py` so the editor's asset generator
  runner lists it. Today the editor has general mesh editing (extrude, inset, bevel, loop cut, snapping),
  prefabs with overrides and object placement, but nothing building-specific and no boolean cuts.
- [ ] **10. Ruin and decay:** collapsed or broken-off buildings (cut heights plus rubble), collapsed upper
  floors, damaged facades, rubble and abandoned cars along streets, overgrowth with the grass and foliage
  systems seeded from street trees and parks, flooded low ground (sea level rise from the DEM), dust haze and
  ash. The damage state per building is the cheapest source of visual variety.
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
| Rubble / gravel | collapse zones and empty lots (authored, stage 10) |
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
so decals or thin meshes, faded for the setting.
