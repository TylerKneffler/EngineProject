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
- Blockout geometry: 33,083 prisms after merging touching footprints of one height band, 723k triangles,
  1.31M vertices in 275 tiles of 512 m.

**Engine requirements found**

- Static mesh memory: every mesh vertex is the 264-byte `AnimationVertex`, so the blockout's 1.31M vertices
  take 341 MiB on disk and the same in memory again. A lean static vertex (position, normal, colour, uv; as
  `TerrainVertex` does) would cut that to about a fifth. Needed before facades multiply the geometry.
- Object count: CPU cost is ~2 ms per 1,000 batch objects (landscape notes), so buildings must stay merged
  per tile (275 objects now), never one object per building.
- Streaming and LOD for city tiles (load rings and coarser per-tile meshes); today all 275 tiles load at start.
- Collision for walking: per-tile mesh colliders, or boxes per building.
- Repository size: the tile meshes are generated (341 MiB) and stored in Git LFS
  (`Engine/Core/Assets/City/**/*.mesh` in `.gitattributes`).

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
- [x] **1. Blockout scene:** `tools/build_city_blockout.py` fetches the data into `.local/city`, extrudes every
  footprint to its roof height on a flat island over water, merges touching footprints of one 3 m height band
  per 512 m tile, colours by age and height, and writes
  `Engine/Core/Assets/Scenes/City/manhattan_blockout.scene` (275 tile objects, island ground with seawall,
  water, sun, haze, flight explorer, four viewpoints). Sources and counts in
  `Engine/Core/Assets/City/Manhattan/source.json`.
- [x] **1b. Street camera route:** "Midtown loop" follows the NYC street centrelines (7th Ave, Central Park
  South, 5th Ave, 42nd St; 3.9 km, closed, eye 2.5 m, at least 8.9 m from any footprint). Its PathCamera
  takes over the view on Play at 12 m/s; `GameBackendCapture --route "Midtown loop"` drives it.
- [ ] **2. Ground:** terrain from the 1 ft DEM resampled to the 4 m terrain grid; building bases at their
  `ground_elevation`; river bed and seawalls; decide map growth or rotation (see distances).
- [ ] **3. Streets and parks:** paint roadbed, sidewalk, curb and park layers from the planimetrics into the
  terrain paint; Central Park and the riverside parks as authored terrain.
- [ ] **4. Building records and layer:** one record per building (BIN, footprint, roof height, ground
  elevation, floors, MapPLUTO class and year, style kit, damage state) in a terrain "Buildings" object layer,
  so buildings stream, collide and can be selected and moved one by one in the editor. The records drive
  what the near rings place (stage 6); the merged tiles keep drawing everything far away. See "Buildings:
  layers, LOD and kits" below.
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
