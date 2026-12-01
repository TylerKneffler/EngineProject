# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

## Landscape demo: make every part authorable in the editor (2026-11-29)

Review of landscape_demo.scene (2026-11-29) found parts a user can't make or change by hand. Rules: .md/AGENTS.md
"Editor-first content and settings": every tunable is a scene, project or component property, and new terrain
edits are `.brush` sections. Each step is done when its property shows in the inspector, applies live or on
reload, and survives undo and save/reload. Check each step against the Vista and MeadowSlope captures, and
expect no look change unless the step says otherwise.

### 1. Lushness: a material parameter and a paint target
Today the tint is a constant twice: Object.hlsl `float3(0.72, 0.92, 0.55)` and
TerrainManagerArchiveMap.cpp `LushTint`. The amount per vertex (`Terrain::lushness`, the world.paint plane) has no
tool that writes it.
- [x] Material parameters `lushTint` (rgb, default 0.72/0.92/0.55) and `lushStrength` (0..1, default 1) in the
      material file, the material inspector and the terrain layer material data. Each layer tints by its own
      values, weighted by its paint weight, so sand and rock can opt out (strength 0) while grass and forest
      soil keep today's look. (2026-11-30: written to the file only when changed; `Material::TerrainLushTint`
      is the tint at full lushness, 8 bits a channel, so the default is 184/235/140 of 255, within 1/255.)
- [x] Object.hlsl reads the per-layer tint from the layer material buffer instead of the constant. The macro map
      composer (`MacroGroundColor`) uses the same values, so near and far match. Cell cache and macro map keys
      cover them. (2026-11-30: the object record is full at 2048 bytes, so `terrainLayerParams.x` now holds
      roughness and normal scale as two halves and `.y` the lush tint; `TerrainLushTint` in Object.hlsl for near
      cells and distant tiles. The macro map key hashes the live layer materials' tints
      (`TerrainManager::LayerLushTint`); the cell cache holds lushness, not the tint, so it needs no key. The
      terrain virtual texture now refills when any layer material's data changes, which it never did.
      Vista/MeadowSlope A/B: the ground matches; the differences are wind-blown grass and leaves.)
- [x] Paint target "Lushness" next to the paint layers in the Paint tool's layer combo (Shift lowers it). It is a
      `.brush` setting: a Paint brush's Terrain section gets `target = layer | lushness`. It is stored in
      `.terrainedit` like hand paint. (2026-11-30: `BrushOptions::lushness`; `.terrainedit` version 4 adds
      lushness entries, read by all four readers and kept when LandscapeGenerate moves sculpts; authored cells
      save `lushness` with the scene when any is set; cell borders average it like weights. Tests:
      TerrainEditingTools `TestLushnessPaint`, `TestEditRoundTrip`, brush preset round trip.)
- [ ] Write hand paint (layers and lushness) back into the paint archive on save. Nothing writes world.paint
      from the engine today; hand paint of either kind lives in the cells' `.terrainedit` on top of it, which the
      macro map and distant paint already read.
- [x] Select tool "Paint layer" works on lushness too, with brush rules (height/slope bands, on/avoid layers).
      (`Terrain::LushnessLayer`.)
- [x] Brush preset `Lush valley floor (paint).brush`: low height band, gentle slopes, on grass and forest soil,
      to repaint after regenerating. (Height <= 60 m fading 20 m, slope <= 15 deg fading 5, strength 0.3. From
      the baked world.paint (`.local/tests/LushnessSurvey.cpp`): lushness lies only on grass and forest soil,
      90 % on slopes under ~16 deg, but height picks it poorly (a band catches 20-30x more ground than is lush:
      it follows flow), so the flow rule below is what finds valley floors again.)
- [ ] Optional: Paint brush rule `minFlow` / `maxFlow` from a flow estimate computed per stroke (D8
      accumulation over the loaded cells), so wet valley floors can be found again without the deleted rules.

### 2. Map-wide apply (paint, placement, lushness, region ops)
Brushes and the Select tool act on loaded cells only (`SceneTerrainTools` `GetLoadedCell`; editorRadius 3 is
about 900 m), but world.paint and world.objects cover 189 x 189 cells.
- [ ] Select tool "Whole map" region shape, plus "Apply to map" for any rule brush (Paint, Place, Foliage,
      lushness). A background job streams cells in batches without drawing them, applies the brush rules per
      cell with a deterministic seed per cell, and writes the paint archive and object archive (or the cells'
      files). It shows progress, can be cancelled, and leaves nothing written if cancelled.
- [ ] Undo for map-wide applies: snapshot the touched archive blocks (paint and object archives are per-cell
      blocks), restored as a single undo step.
- [ ] Terrain generator window: an "after generating, re-apply" list of brushes (e.g. Lush valley floor,
      Meadow grass, Oak stand). This is saved with the scene, so a new map comes out painted and planted
      instead of carrying paint that no longer fits.
- [ ] Rebuild the landscape demo's paint and forests through it once. Compare against the current archives at
      Vista and MeadowSlope; differences are expected and go to the user for a look check.

### 3. Placement clustering (so bushes need no bake tool)
- [x] BrushPlacement `clusterSize` (m), `clusterCoverage` (0..1) and `clusterSeed`: placements only where a
      cluster noise is above the coverage threshold. This is what LandscapeBushBake does (Rate .08, ClusterSize
      16, Coverage .25, Margin .8). Shown in the brush inspector, saved in `.brush`.
      (2026-11-30: `BrushPlacement::ClusterWeight` is GrassField's bush cluster noise and threshold, as the bake
      used it, over the target's X/Z; plus `clusterScatter`, the share kept between clusters (the bake's .08
      floor). Coverage 0 leaves only the scatter, 1 places exactly as unclustered. Applies to Place strokes and
      region placement (`PlaceOverArea`), not to erasing. Written to `.brush` only when clusterSize > 0. Brush
      inspector Placement section: Cluster size, Cluster coverage, Between clusters, Cluster seed. Tests:
      TerrainEditingTools `TestPlacementClusters`. Not ported: the bake's Margin .8 (it kept bushes off cell
      edges of its per-cell loop; brushes place across cells) and its 70 % favoured species per 16 m cluster
      cell. The inspector fields are unchecked by hand in the editor.)
- [ ] `Meadow bushes (place).brush` uses it. Re-place the "Landscape bushes" layer with step 2, then delete
      .local/tests/LandscapeBushBake.cpp. (2026-11-30: the brush now has the bake's settings: scan_bush and
      scan_bush_tall meshes at 0.75-1.25, density .08, clusters 16 m / .25 / scatter .08 / seed 18731, on grass
      and forest soil (>= .5), slope <= 56 deg (normal.y >= .55), 2.9 m off trails (the bake's trail share
      > .45), aligned to the ground, sunk .05 m, min spacing 1 m. Re-placing the layer and deleting the bake
      wait for step 2's map-wide apply.)

### 4. Object layer settings: full editor, GrassField included
The Objects tool's "Layer..." popup (SceneView.cpp ~986) shows only 5 distances. `Settings::From` doesn't copy
the layer's components back, so a GrassField edited on a cell's layer object is lost.
- [x] Popup (or a "Terrain layers" panel on the TerrainManager inspector) with every `TerrainObjectLayer::Settings`
      field: hysteresis, LOD reference height, screen LOD selection and pixels, shadow fade, shadow LOD, far
      objects, snap/conform to ground, detail layer.
      (2026-11-30: a panel, TerrainManager inspector > "Object layer settings"
      (TerrainManagerObjectLayerUi.cpp): a layer combo (added layers, ones with settings, loaded cells' layers),
      every field, the detail layer as a combo of the project layers. It is an IInspectorUi section, so the
      ordinary component inspector draws the templates in it. The Objects tool's popup keeps its 5 distances and
      gets "All settings and components...", which selects the manager on that layer.)
- [x] The layer's component templates (`Settings::components`) edited with the ordinary component inspector:
      add/remove a component, and GrassField's properties drawn from its PROPERTY reflection on a temporary
      object, then serialized back into the template. Applying the template reaches every loaded cell's layer.
      (2026-11-30: temporary components cached per layer/index/type; "Add component..." offers the registered
      types. `Settings::ApplyTo` now removes components an earlier template added that the new one lacks (ones
      from a setup hook stay), skips a component already equal to the template (no rebuild), and puts the
      detail layer back to the components' choice when it is cleared.)
- [x] `Settings::From` copies components too, so "take settings from this cell's layer" round-trips.
      (2026-11-30: From already copied them; what was missing was a way to take them back.
      `TerrainManager::TakeObjectLayerSettings` (keeps the detail layer choice), from the Terrain Object Layer
      inspector's "Use as the layer's settings" on a cell's layer object, or "Take from a loaded cell's layer" in
      the panel. Test: TerrainEditingTools `TestObjectLayerTemplates`.)
- [x] Undo/redo of layer setting edits (currently `m_terrainSettingChanged` only marks the scene dirty).
      (2026-11-30: the panel's edits are inspector edits of the manager (OnComponentsChanged, one step per drag);
      the popup's `m_terrainSettingChanged` already reached `ReportSceneEditInProgress` -> `MarkSceneEdited`
      through `m_terrainEditActive`, so it was a snapshot undo step too. Undo reloads the scene, and the
      manager's saved `objectLayerSettings` re-apply to the cells (tested through Serialize/Deserialize). Not
      yet tried by hand in the editor.)

### 5. Terrain paint layers editable
The inspector shows `terrainLayers` as read-only labels (TerrainManagerSerialization.cpp ~803).
- [x] Edit a layer's material (asset field, accepts drag-and-drop) and preview colour; add, remove and reorder
      layers. (2026-11-30: "Paint layers" in the TerrainManager inspector's "Terrain layout and baking"
      (TerrainManagerPaintLayers.cpp): material picker, preview colour (cells rebuild when the drag ends),
      Up / Down / Remove, Add layer (starts as the last layer's material), Default paint layer combo, progress
      and Cancel while a change runs. Not yet exercised by hand in the editor.)
- [x] Remove and reorder remap the paint archive, cell `.terrainedit` paint, brush layer references (by
      material name, already order-independent) and `defaultPaintLayer`. Add appends an empty weight plane.
      This needs a background job over the archive, with undo through an archive snapshot.
      (2026-11-30: `TerrainLayerRemap`, `TerrainPaintArchive::Remap` (8-bit planes per cell on workers,
      written beside the archive, renamed over it; a cancel writes nothing) and `RemapEditFile`. Removed
      weight goes to the layers mixed with it, else to the default. `volumeSteepLayer` follows too. Undo:
      the scene records `paintLayoutRevision`; snapshots of the archive (hard link) and the edits are taken
      around each change in a per-session temp folder and restored by Deserialize. Not remapped:
      GrassField `proceduralLayerMask` (a layer bitmask) and authored cells' own layer lists. Tests:
      TerrainEditingTools `TestPaintLayerRemap`, `TestPaintLayerEdits`.)
- [x] The renderer's layer slices (6 layers today: slice 0 = layers 0-3, slice 1 = layers 4-5 plus lushness)
      allow up to the shader's maximum. A layer count over that is refused in the UI with the reason.
      (2026-11-30: `TerrainManager::MaxPaintLayers` = `TerrainLayerArrays::MaxLayers` = 6, static_asserted
      against the object record's per-layer arrays; draw preparation uses the constant; Add layer is
      disabled at 6 with `PaintLayerLimitReason` shown.)

### 6. Generator features as editable settings
Lake positions and radii, the start, the hills and the escarpment are constants in LandscapeGenerator.cpp
(43-49). The window only turns them on or off.
- [x] `LandscapeGeneratorSettings`: lakes list (centre, radius, depth, shoreline noise), start/lowland
      centre and radius, hills (height, clear and reach radii), escarpment (centre, facing, height, half
      length, back). Today's values are the defaults; the map must come out bit-identical with them
      (TestLandscapeGenerator). (2026-11-30: `lakeBasins` (`LandscapeLake`), `startX/Z`, `lowlandRadius`,
      `startPadRadius`, `hill*`, `escarpment*` (facing a vector, normalized when used), all doubles so the
      defaults stay exact; the start also centres the ranges' rim. Edited in the window's Start/Hills/
      Escarpment/Lakes sections (add/remove lakes). `TestLandscapeGeneratorDefaults` checks three maps
      against signatures taken from the old code (defaults, features off, seed/relief/water varied) and that
      each feature setting changes the map. `LandscapeGenerate --settings/--write-settings` read and write
      the block as JSON.)
- [x] Saved with the scene (a generator settings block on the TerrainManager), so the window opens with the
      map's own values. (2026-11-30: `TerrainManager::generatorSettings` (optional, key `generatorSettings`),
      written on the first edit in the window or on Generate; window edits are scene edits (undo/redo sync
      back into the window). Inspector shows whether the block is saved. Test: round trip through the
      manager, the scene XML and the undo snapshot. Not yet exercised by hand in the editor.)
- [x] Scene View gizmos while the window is open: lake circles, start, escarpment line with facing arrow,
      dragged in place. (2026-11-30: `Scene/SceneGeneratorGizmos.*`: lake centre/radius, start and lowland
      radius, escarpment centre/half length/facing/back handles; hill rings drawn; outlines drape over loaded
      cells, at the water level beyond. Drags snap to whole metres (facing to whole degrees) and are one undo
      step. Built, not yet tried by hand.)
- [x] Water level change: offer to move the "Lake water" object and the explorer's `flightMinimumHeight` with it.
      (2026-11-30: when the water level and the "Lake water" plane differ the window offers "Move the water
      plane and flight floor" (every FirstPersonController's floor moves by the same delta; one undo step) or
      "Keep". After generating, the plane is still resized with the map but no longer moved in height
      automatically. Not yet tried by hand.)

### 7. Splines drawn on the terrain (trails, routes)
Trails (60 splines, 4,292 points) and routes (FlightTour 443 points, walks 68 and 90) came from scripts. Points are
child objects moved one at a time with the gizmo.
- [x] SplinePath edit mode in the Scene View: click on the terrain to append a point, Ctrl-click to insert
      between, Delete to remove, drag points along the ground. The point's height comes from the ground plus a
      SplinePath `groundOffset` property (0 for trails, 1.7 m walks, 30/60 m flights).
      (2026-11-30: Scene/SceneSplineTool, in Object mode with a path or one of its points selected: "Edit path"
      button in the viewport's lower left, or P; Esc ends. Ground = the Terrain Manager's field
      (`groundObjectName`, empty: the scene's first), else Terrain components. Gizmo hidden while it is on.
      Each click, drag or delete is one undo step (reported like a gizmo drag). Not yet tried by hand in the
      editor.)
- [x] SplinePath "Follow ground" settings: offset, smoothing window (m) and "highest ground within window"
      (what add_flight_route.py does), re-run on demand or on terrain edits.
      (`groundOffset`, `followGroundWindow`, `followGroundHighest`, `followGroundOnTerrainEdit`; inspector
      button "Follow Ground"; Path/SplineGround.h `FollowGroundHeights`. Highest: max ground within +-window/2
      along the path (sampled between points too), eased by a mean over +-window/4, never under ground + offset;
      add_flight_route.py's 0.6 x clearance floor is gone. On terrain edits: the Scene View re-runs it when the
      manager's terrain field revision changes. Test: .local/tests/SplineEditingTests.cpp.)
- [x] "Resample points" (spacing in m, simplify tolerance) so a hand-drawn line gets even control points.
      (`resampleSpacing`, `resampleTolerance`, inspector button; even points fitted to the length, then
      Douglas-Peucker; point objects reused, extra ones added or removed, "Point N" renumbered.)
- [x] TerrainTrail updates its carve and paint live while points move (check how much rebuild that costs per
      edit).
      (It already republished every editor frame; paint is live, the carve reloads cells 400 ms after the last
      edit. Measured (SplineEditingTests, 60 synthetic trails of the demo's size, 16k segments): a drag on the
      870-point trail cost 740 ms per edit, all in sampling (EvaluatePosition per sample); now
      `SplinePath::SampleCurve`: 9 ms per edit = network rebuild 7.4 ms + GPU pack 1 ms (3.5 MB texture
      re-uploaded); carving a 128 m cell 0.14 ms. Loading all 60 trails publishes 60 network rebuilds: 310 ms.)

### 8. Tree crown table and card crowns from the editor
- [ ] Add tools/measure_tree_crowns.py and tools/bake_card_crowns.py to AssetGeneratorRunner (the Tools menu's
      asset generators), with their outputs reloaded (tree_crowns.json, card crown textures). The TerrainManager
      reloads `canopyCrownTable` when the file changes.

### 9. Stop the Python builder from overwriting the scene
`write_scene` in build_landscape_demo.py rebuilds the scene and drops hand-added objects (path cameras,
Performance overlay, anything new) and every TerrainManager setting not in its list.
- [x] Remove `write_scene`, `add_landscape_viewpoints` and `add_flight_route` from the builder's default run
      (heights come from the editor generator now). Keep viewpoint and route finders only as opt-in helpers that
      edit named objects in place and never remove others.
      (2026-11-30: `write_scene` (and its atmosphere/water/manager writing) is deleted; with no option the
      builder prints its help. `--viewpoints` and `--flight-route [--clearance m]` run the finders.
      `add_landscape_viewpoints.update_scene_items` edits the scene text in place: a found object gets only its
      position, camera target or route points; its other settings stay; missing ones are added after Vista
      (routes after FieldWalk); no other object is touched, re-marked static or removed (the walk camera is no
      longer deleted). Checked on the scene text in memory: only the named objects' lines change.)
- [x] Python heights path: retire it in favour of `LandscapeGenerate` (CLI), or document it as reference only.
      (2026-11-30: retired the write: the script no longer writes world.heights or deletes sculpt edits
      (`write_archive`, `remove_stale_edits` removed). The pipeline stays as the reference for
      LandscapeGenerator.cpp, runnable with `--preview <png>` (in memory, PNGs only). The docstring and help
      point to LandscapeGenerate / Tools > Terrain generator.)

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
     the curb lines; a share of dashes dropped or faded for the setting.
  5. Park interiors from OpenStreetMap: paths, lawns, woods, water, ball fields (Central Park, riverside parks).
  6. Street trees (Street Tree Census, with species and trunk size) as placements in a terrain object layer.
  7. Weeds in cracked asphalt near parks and along curbs through the lushness channel; grass allowed back
     onto chosen trails for overgrowth.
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
  ash. The damage state per building is the cheapest source of visual variety. Rubble piles, craters,
  sinkholes, collapsed street sections and exposed subway trenches need the terrain detail brush (10a).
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
  - Meshing cost: a 4x chunk walks ~2 million fine cells (0.8-1.6 s on a worker, measured on a chunk with
    a 16 m wall); only the shell near the surface needs visiting. Fine for walking, slow for driving.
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
  6. **Grass and paint:** grass and placements keep off stamp footprints (overgrowth allowed back on purpose).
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
    stamps draw over uncut ground there); the stroke-laid Road brush and street generator (5); grass and
    placements off footprints (6, grass grows under an open-mesh road); the footprint cuts everything within
    a few metres of the stamp's height, walls included (a piece's band reaching a cliff foot cuts a hole).
    Editor round trip (place, undo, save, reload) not yet tried by hand.
  Limits: footprints are outlines seen from above, so only stamps without overhangs stitch (roads, slabs,
  plazas, rail beds); cliffs and overhangs stay volume edits.
  Still needed from 10b for the rest of the terrain near the player: faster detail meshing (only cells near
  the surface; driving needs ~0.5 s a chunk), the distant-terrain hand-over, and simplifying detail chunks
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
so narrow trails or thin meshes, faded for the setting.

### Roads, curbs and markings (2026-11-30)

| Feature | How | Why |
|---|---|---|
| Road surface and grading | terrain trails along the street centrelines | shaded per pixel on every level, carved into cells, ground cover keeps off |
| Curb step | stretched box placements along the curb lines, streamed colliders | the volume terrain (surface nets, 1-2 m samples) rounds a 15 cm step into a 1-2 m ramp |
| Sidewalks | terrain level (block interiors), concrete paint | the carved road sits lower; no slabs needed |
| Lane markings, crosswalks | narrow trails on a road-paint layer (to test), else thin quad strips | colour, not shape; the engine has no projected decals |

Open questions: whether trails about 10 cm wide render cleanly and what thousands of short marking segments
cost in the trail network (bin grid); a road-paint layer uses one of the 6 paint layers.
