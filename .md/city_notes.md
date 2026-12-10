# City: reference notes

Reference for the Manhattan city scene (branch `city-scene`): measurements, data sources, the ground paint and
road plans, and the mesh stamp plan. Moved out of `todo.md` on 2026-12-03; open work is in `todo.md`, finished
work in `todo_history.md`, building design in `buildings_notes.md`.

## Requirements (measured 2026-11-30 from the downloaded data)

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
  archive; 4,255 (buildings over 60 m) stay in an always-loaded scene layer. Since 2026-12-03 37,641 of
  them are assembled buildings streamed from `world.buildings`, their boxes kept as far stand-ins and
  colliders (buildings_notes.md "Streaming with the cells"). Object archive version 4 stores exact positions and yaws for stretched or `exact` layers (version 3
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

## Data sources (open, free to use)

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


## Mesh stamps (stage 10c plan, 2026-11-30)

As written; steps 1, 3, most of 4, the brush part of 5 and step 6 are done (todo_history.md).

- [ ] **10c. Roads everywhere as stitched mesh stamps (plan, 2026-11-30, replaces the carve plan):** the
  whole island is play area. Roads, sidewalks, curbs, plazas, slabs and manholes are stamps that bring
  their own authored mesh (few triangles, exact curbs, own material and UVs), and the volume terrain makes
  way for them and joins their edges into one continuous surface. Detail sampling (10a) stays for organic
  shapes (rubble, craters, collapsed streets, cliffs).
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
  Limits: footprints are outlines seen from above, so only stamps without overhangs stitch (roads, slabs,
  plazas, rail beds); cliffs and overhangs stay volume edits.
  Still needed from 10b for the rest of the terrain near the player: faster detail meshing (done: ~0.1-0.16 s
  a 4x chunk on one thread, see 10b), the distant-terrain hand-over, and simplifying detail chunks
  (error-limited edge collapse, chunk-face vertices fixed) so flat detail ground also stays low in triangles.

## Ground paint from map data (2026-11-30)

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

**Parks' paved features (2026-12-10):** the Parks layer's courts (4910xx), hard ball fields (490010),
pools (495000), running tracks (496000) and rinks (497000) are painted concrete
(`city_streets.PAVED_PARK_CODES`, fetched with `sub_code` into `.local/city/streets/parks_features`).
Park boundaries (498000), Greenstreets, football and soccer fields (often turf) and grassy ball fields stay
green.

**Paved layer textures (intact city, `tools/city_streets.py` write_materials):** concrete is PavingStones112
(5 ft flags, 7.6 m a repeat, on the city frame's axes). Asphalt (2026-12-10) is Asphalt020L, smooth grey
asphalt with darker tyre-worn bands, 4.6 m a repeat, its colour map tinted (`baseColorTextureTint`; the
terrain ignores a layer's `baseColor`) so its mean stays the measured 0.075, 0.075, 0.08 and the distance
looks as before. No occlusion map: Asphalt020L's averages 0.62 and darkened the street and its paint by
about 40 %. Both ambientCG CC0. The setting has its own cracked asphalt (apocalypse_notes.md).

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


## Roads, curbs and markings (2026-11-30)

| Feature | How | Why |
|---|---|---|
| Road surface and grading | terrain trails along the street centrelines | shaded per pixel on every level, carved into cells, ground cover keeps off |
| Curb step | stretched box placements along the curb lines, streamed colliders | the volume terrain (surface nets, 1-2 m samples) rounds a 15 cm step into a 1-2 m ramp |
| Sidewalks | terrain level (block interiors), concrete paint | the carved road sits lower; no slabs needed |
| Lane markings, crosswalks | narrow trails on a road-paint layer (to test), else thin quad strips | colour, not shape; the engine has no projected decals |

Open questions: whether trails about 10 cm wide render cleanly and what thousands of short marking segments
cost in the trail network (bin grid); a road-paint layer uses one of the 6 paint layers.

Superseded by the road system proposal below (2026-11-30): markings and curbs are not placed objects.


## Scale check (2026-12-03)

Measured against NYC practice: kit floors (tenement 3.0 m, brownstone 3.2, loft 4.2, towers 3.2-4.1 with
5 ft / 1.524 m mullions), street furniture (cobra-head lights 9 m with a 2.2-2.8 m arm, signal heads 0.36 x
0.95 m at 4.9 m clearance, stop sign 0.76 m at 2.15 m, name blades 1.2 m at 3 m, hydrant 0.78 m, litter
basket 0.6 x 0.85 m) and lane lines (12 cm) are about real. Fixed:

- **Travel lanes:** `city_streets.lanes_spec` shared the curb-to-curb width among the survey's travel lanes, so
  39 % of the city's lanes were over 4.5 m and 989 about 6 m (one lane in a 12 m one-way street).
  `fit_lanes` now gives lanes over 3.6 m parking on a side without it and/or more lanes, the layout with the
  fewest additions whose lanes are 2.9-3.6 m (nearest 3.3); none fits: as it was (the 30 ft side street's
  2.4 m parking each side and one 4.3 m lane is the city's own standard, so those stay). The exported scenes
  were refitted in place (`tools/city_lane_widths.py`: 1,247 city roads, 3 in the road test's excerpt; the
  roadbed, curbs and sidewalks unchanged).
- **Tower facades:** curtain-wall pieces were 4 bays (6.1 m) wide and an edge took whole blocks, so 21 % of
  tower edges squeezed a block below 0.8 (to 0.16 on 1 m jogs) and 6 % stretched it past 1.25; pieces are
  one bay wide now (`blockBays` 1): 2.7 % and 2.1 % (edges of about 1 m and 2 m, where neither one bay nor
  two fits).
- **Props on textured kits:** the shared props (scaffolding, lamps, awnings, signs, roof props) were written
  without the texture mask, so the kit's facade texture covered them (a scaffold's debris net was green
  brick); masked now (only kit surfaces such as a bulkhead's brick take it).

Not a fault: kit materials are world-space triplanar, so stretched modules (plain walls, party walls) keep
their texture's scale.

## Parking stalls (2026-12-03)

Most Manhattan curbside parking is unmarked (meters or signs only); marked stalls are for chosen stretches,
set per road on its RoadKit (`parking`: from, to, side, stall length). Parallel stalls 6.1 m (20 ft) on the
2.4 m P lane: a line along the lane's traffic edge, a tick at each stall end, cleared at junctions. The city
export adds none; place them by hand in the editor (road kit tool K, "Parking stalls").

## Road system proposal (2026-11-30)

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

## Curb lines: chain, cut, heal (2026-12-09)

`BuildRoadCurbLines` (RoadCurbs.cpp) makes the curb outlines in three steps:

1. **Chain.** Corners, caps and edge pieces whose ends lie within 3 cm are chained into lines (`ChainRoadCurbLines`).
2. **Cut.** `CutRoadCurbsInRoadbeds` cuts each line where it runs more than 0.1 m into another curbed road's roadbed. This covers roadways that overlap, such as a narrow street drawn over an avenue's edge or two roads sharing a stretch.
   - A segment's bed counts only straight across it. At the road's own ends it is inset by 1 mm, so a join or step piece on a road's end line is not inside it. With 5 cm, a 10 cm strip across every junction node counted as outside, and curb bits survived there.
   - A capped free end counts as its half circle.
   - Uncurbed roads (highways, ramps) cut nothing.
3. **Heal.** `HealRoadCurbGaps` joins open ends within 2.5 m, so the two cut curbs meet round both beds.
   - Then (2026-12-10) ends up to 8 m apart join when the gap runs along a curbed roadbed's edge: every point within 0.5 m of an edge and none inside an uncurbed bed. Two curbs cut a few metres apart on an avenue's edge (a sidewalk island between two streets at a busy node) meet along it; a gap across a road (deep inside its bed) or across a sidewalk (off every edge) stays open. In this pass a line closes on itself only when it is at least four times the gap long, so a short straight curb is not folded into a ring.

Where a corner's two edges meet inside a third road of the junction, the corner becomes two sub-corners rounding that road's edge, joined along it. The edge is taken straight from the node, so this stands only if the join stays within 1 m of the road's real edge (2026-12-10); two roads side by side touched it 50 m out and drew a 97 m join along its centre line. Otherwise the plain corner is kept and the cut trims it.

At a corner with an uncurbed road (a highway or ramp), no corner piece is drawn. The curbed road's curb runs to where the two roadbed edges meet, and the junction fill keeps its arc. Before 2026-12-09 the curb stopped at the arc's tangent point, the corner radius (3 m) or more short of the highway.

If a cut's end is still open after healing, that one cut is undone: the line is cut again without it, so that stretch of curb stays. This happens when the other road's curb ends too far off, for example at a width step, a cap on another road's end, or a busy junction. Without this fallback, open ends grew from 589 to 834. Until 2026-12-09 the whole line was restored instead, which also lost the good cuts on long block outlines.

Results on the city's 3,037 roads (`RoadSystemTests` with `ROAD_CITY_ROADS`):

| | No cutting | Whole lines restored | Single cuts undone |
|---|---|---|---|
| Open curb ends not at a highway | 589 | 470 | 457 |
| Closed lines | 3,149 | 3,206 | 3,211 |
| Curb more than 0.5 m inside a curbed bed (`.local/roads/faults/inside.py`) | 5,787 m | 2,739 m | 1,898 m |
| Curb build time | 49-58 ms | about 225 ms | about 245 ms |

Along-edge heal (2026-12-10, measured with `.local/roads/faults/faults.py`, which counts an end within 1.5 m of a highway's bed as at the highway; so its numbers differ from the table's): open ends not at a highway 434 -> 392, curb more than 0.5 m inside a curbed bed 2,169 -> 1,716 m, closed lines 3,209 -> 3,226, build time unchanged.
With the sub-corner edge check after it (2026-12-10): 386 open ends, 1,600 m inside, 3,228 closed lines.

Known limit (2026-12-10): a node's arms take the road's direction at the station (`makeArm`, `Polyline::At`), so at a road's inner vertex the arm leaving backward points along the next segment, reversed: a sharp bend at a node reads as straight on. Fixing it alone made other junction cases worse (the logic was tuned on these arms); see road.md "City curb faults left".

The build time is in sampling the lines every 0.5 m against the bed grid.

## Hierarchical far city (C5)

Plan item C5 of the frame pipeline (todo.md): the distant city loaded and tested as a few coarse things,
not as every placement. Written 2026-12-06 from the code and the last Midtown loop bench (DX12, 1080p,
`ab80/b2anw`, medians per frame): 762k placements in the funnel, 657k of them sent to the GPU cull,
11.8k drawn; 435k rejected as outside the view, 142k past their draw distance, 144k occluded, 25k behind
terrain (the ~570k of the todo item is outside + beyond). 62 far object blocks.

**Where the placements come from (offline counts, `world.objects` and the kit):**

| Content | Count | Loaded and tested |
|---|---|---|
| Road kit items (`RoadKit`, 3,037 roads; parked cars, abandoned traffic, rubbish, lights, signs) | all roads, always loaded | `SharedPrefabParts`, one entry per part and level (~180 entries); small per-road blocks merged per 2,048 m square (`mergeCell`). Items reach 40-600 m (`viewDistance`), so a square near the camera sent all its items, each level band separately, to the GPU cull |
| Stand-in boxes ("Assembled buildings" 63.6k, "Buildings" 8.4k) | far object blocks (1 km, `farObjectBlockCells` 8) out to `farObjectRadius` 48 cells (6 km) | instanced per 256 m tile, CPU block test then per placement on the GPU; view distance 30 km |
| Overgrowth trees (101.7k, `farObjects`) | far blocks as their last level, impostors past 4 km | as above |
| Street trees (62.4k), park trees (33.2k) | the archive's templates have `farObjects` off, so only the loaded cells (3 rings, 384 m) draw them | near blocks |
| Far meshes (`BuildingFarMeshes`) | per streamed cell inside the loaded rings, past `nearDistance` 150 m | one mesh per material per cell |

**Stages:**

1. **Road kit items listed only near the camera** (done 2026-12-06, not yet measured). `SharedPrefabParts`
   entries with a cull distance (`nearReach`) put every placement into a merged block per `nearCell`
   square (256 m) by its own position, and only squares whose placements' box lies within reach +
   `nearMargin` (32 m) of the game camera are in the part's block list (dropped past reach + 2 margins;
   re-listed when the camera moves half a margin, by looking up only the squares around it). A square's
   merged block is built when first listed and kept; a road rebuild re-merges only its squares. Settings:
   the kit's `nearCell` / `nearMargin` (`road_kit.json`, written by `tools/apocalypse_road_kit.py`; 0 turns it
   off, back to `mergeCell`). A/B: `ENGINE_SHARED_PARTS_NEAR=0`. Off without fair-visibility LOD
   (`ENGINE_FAIR_LOD=0`), where cull distances scale with quality and zoom. `ENGINE_SHARED_PARTS_LOG=1`
   prints the listed near cells and their placements once a second. Expected: the funnel's placement
   total and `instances_submitted` drop by the far kit items (totals are not comparable with older runs);
   block tests per pass about the same (~20 squares per part instead of every 2 km square of the island).
   Limits: other views (portals, probes) see kit items only near the game camera.
2. **Stand-in boxes merged per ring, baked with the city.** Far blocks of boxes become one mesh per
   material per 1 km block past ~1.5 km, and per 4 km block past ~4 km (the far-mesh vertex format and
   material, `BuildingFarMesh`), baked offline from `world.objects` into the far-mesh cache next to
   `FarBuildings` (a tool, like `tools/city_building_archive.py`; the engine only loads them). The
   instanced boxes stay inside ~1.5 km, where occlusion per box pays. Scene settings: the ring distances.
   Cuts 63k+ always-loaded placements and their per-tile tests to a few hundred draws.
3. **Far-mesh cells merged per ring.** `BuildingFarMeshes` cells (one per streamed cell) merged again
   into 1 km meshes once all their buildings are far, so the loaded rings past ~500 m are a few draws;
   handover by the existing cell handover fade.
4. **Trees past their near range:** overgrowth trees in far blocks as impostor batches per 1 km block
   (one instanced draw per block and impostor, distance-listed like stage 1); decide with the user
   whether street and park trees should reach past the loaded cells at all (their layer settings in the
   scene say 900 m and far impostors, the archive templates say no far objects; the templates win in
   `FarPlacements`).
5. Rings switch with hysteresis on the simulation thread (C2: built on workers, applied when ready).

What to check for stage 1: Midtown loop median and `instances_submitted` /
`funnel_placement_*` with and without `ENGINE_SHARED_PARTS_NEAR=0`; views "Times Square street" and
"Ruins partly collapsed view" identical but wind (no kit item missing at the edge of its view distance);
cars and lights appearing at their view distance while the path camera moves (none pop in nearer).
