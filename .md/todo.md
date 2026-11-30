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
- [ ] Material parameters `lushTint` (rgb, default 0.72/0.92/0.55) and `lushStrength` (0..1, default 1) in the
      material file, the material inspector and the terrain layer material data. Each layer tints by its own
      values, weighted by its paint weight, so sand and rock can opt out (strength 0) while grass and forest
      soil keep today's look.
- [ ] Object.hlsl reads the per-layer tint from the layer material buffer instead of the constant. The macro map
      composer (`MacroGroundColor`) uses the same values, so near and far match. Cell cache and macro map keys
      cover them.
- [ ] Paint target "Lushness" next to the paint layers in the Paint tool's layer combo (Shift lowers it). It is a
      `.brush` setting: a Paint brush's Terrain section gets `target = layer | lushness`. It is stored in
      `.terrainedit` like hand paint, and the TerrainManager writes it back into the paint archive on save.
- [ ] Select tool "Paint layer" works on lushness too, with brush rules (height/slope bands, on/avoid layers).
- [ ] Brush preset `Lush valley floor (paint).brush`: low height band, gentle slopes, on grass and forest soil,
      to repaint after regenerating.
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
- [ ] BrushPlacement `clusterSize` (m), `clusterCoverage` (0..1) and `clusterSeed`: placements only where a
      cluster noise is above the coverage threshold. This is what LandscapeBushBake does (Rate .08, ClusterSize
      16, Coverage .25, Margin .8). Shown in the brush inspector, saved in `.brush`.
- [ ] `Meadow bushes (place).brush` uses it. Re-place the "Landscape bushes" layer with step 2, then delete
      .local/tests/LandscapeBushBake.cpp.

### 4. Object layer settings: full editor, GrassField included
The Objects tool's "Layer..." popup (SceneView.cpp ~986) shows only 5 distances. `Settings::From` doesn't copy
the layer's components back, so a GrassField edited on a cell's layer object is lost.
- [ ] Popup (or a "Terrain layers" panel on the TerrainManager inspector) with every `TerrainObjectLayer::Settings`
      field: hysteresis, LOD reference height, screen LOD selection and pixels, shadow fade, shadow LOD, far
      objects, snap/conform to ground, detail layer.
- [ ] The layer's component templates (`Settings::components`) edited with the ordinary component inspector:
      add/remove a component, and GrassField's properties drawn from its PROPERTY reflection on a temporary
      object, then serialized back into the template. Applying the template reaches every loaded cell's layer.
- [ ] `Settings::From` copies components too, so "take settings from this cell's layer" round-trips.
- [ ] Undo/redo of layer setting edits (currently `m_terrainSettingChanged` only marks the scene dirty).

### 5. Terrain paint layers editable
The inspector shows `terrainLayers` as read-only labels (TerrainManagerSerialization.cpp ~803).
- [ ] Edit a layer's material (asset field, accepts drag-and-drop) and preview colour; add, remove and reorder
      layers.
- [ ] Remove and reorder remap the paint archive, cell `.terrainedit` paint, brush layer references (by
      material name, already order-independent) and `defaultPaintLayer`. Add appends an empty weight plane.
      This needs a background job over the archive, with undo through an archive snapshot.
- [ ] The renderer's layer slices (6 layers today: slice 0 = layers 0-3, slice 1 = layers 4-5 plus lushness)
      allow up to the shader's maximum. A layer count over that is refused in the UI with the reason.

### 6. Generator features as editable settings
Lake positions and radii, the start, the hills and the escarpment are constants in LandscapeGenerator.cpp
(43-49). The window only turns them on or off.
- [ ] `LandscapeGeneratorSettings`: lakes list (centre, radius, depth, shoreline noise), start/lowland
      centre and radius, hills (height, clear and reach radii), escarpment (centre, facing, height, half
      length, back). Today's values are the defaults; the map must come out bit-identical with them
      (TestLandscapeGenerator).
- [ ] Saved with the scene (a generator settings block on the TerrainManager), so the window opens with the
      map's own values.
- [ ] Scene View gizmos while the window is open: lake circles, start, escarpment line with facing arrow,
      dragged in place.
- [ ] Water level change: offer to move the "Lake water" object and the explorer's `flightMinimumHeight` with it.

### 7. Splines drawn on the terrain (trails, routes)
Trails (60 splines, 4,292 points) and routes (FlightTour 443 points, walks 68 and 90) came from scripts. Points are
child objects moved one at a time with the gizmo.
- [ ] SplinePath edit mode in the Scene View: click on the terrain to append a point, Ctrl-click to insert
      between, Delete to remove, drag points along the ground. The point's height comes from the ground plus a
      SplinePath `groundOffset` property (0 for trails, 1.7 m walks, 30/60 m flights).
- [ ] SplinePath "Follow ground" settings: offset, smoothing window (m) and "highest ground within window"
      (what add_flight_route.py does), re-run on demand or on terrain edits.
- [ ] "Resample points" (spacing in m, simplify tolerance) so a hand-drawn line gets even control points.
- [ ] TerrainTrail updates its carve and paint live while points move (check how much rebuild that costs per
      edit).

### 8. Tree crown table and card crowns from the editor
- [ ] Add tools/measure_tree_crowns.py and tools/bake_card_crowns.py to AssetGeneratorRunner (the Tools menu's
      asset generators), with their outputs reloaded (tree_crowns.json, card crown textures). The TerrainManager
      reloads `canopyCrownTable` when the file changes.

### 9. Stop the Python builder from overwriting the scene
`write_scene` in build_landscape_demo.py rebuilds the scene and drops hand-added objects (path cameras,
Performance overlay, anything new) and every TerrainManager setting not in its list.
- [ ] Remove `write_scene`, `add_landscape_viewpoints` and `add_flight_route` from the builder's default run
      (heights come from the editor generator now). Keep viewpoint and route finders only as opt-in helpers that
      edit named objects in place and never remove others.
- [ ] Python heights path: retire it in favour of `LandscapeGenerate` (CLI), or document it as reference only.
