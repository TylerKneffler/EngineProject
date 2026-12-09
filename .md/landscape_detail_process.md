# Landscape demo: how terrain and object detail changes

The current state (2026-11-27, uncommitted since c1d816d8) of every mechanism that changes how much
detail the landscape demo draws as the camera moves, what drives it, the settings behind it, and what
is known to still be visible. Values are the demo scene's (`Engine/Core/Assets/Scenes/terrain/landscape_demo.scene`).

The rule the user set: a change of detail should be driven by distance, not by a timer. The next
level is ready before the camera reaches the change. Both levels are drawn across a band, then the
old one is released. Where two pieces meet, the edge does not change.

## 1. Terrain

### 1.1 Loaded cells (volume terrain)

- **Where:** cells within `loadedRadius` = 3 cells of the viewer's cell (one cell is 128 m), kept
  loaded for `unloadMarginCells` = 1 more cell, so a cell crossed back and forth is not reloaded.
  Each loaded cell is a `VolumeTerrain`: a density volume at 2 m samples (`volumeSampleSpacing`),
  meshed with surface nets.
- **Fixed cell edges** (`TerrainManager.volumeFixedEdges`, on; inspector "Fixed terrain cell edges"):
  - Each cell is split into 4 × 4 chunks of 32 m (`chunkCells` 16).
  - The ring of 12 chunks along the cell's edges is always meshed at 4 m, the far terrain's spacing
    (`BorderLevel`). The 4 middle chunks are always at full 2 m detail.
  - A neighbouring cell never joins this cell's sheet: every cell closes exactly on its own faces,
    from the shared face samples.
  - The same edge is produced whether the neighbour is loaded, unloaded, far terrain, or changing.
- **Detail changes inside a loaded cell:** none. Levels never change, so there are no swaps, no
  cross-fades and no geomorph.
- **Cost of this:**
  - Trails that cross a cell's edge ring are meshed at 4 m there (blurrier).
  - About 175k triangles for 49 cells; terrain GPU time is unchanged at about 2 ms.
- **With fixed edges off** (the older mode, kept for A/B):
  - Chunks pick level 0-3 by distance (`volumeLod1/2/3Distance` 160/320/640 m, ±10 % hysteresis).
  - Levels are chosen for all cells together in steps of `lodStepMetres` (16 m).
  - A step swaps on one frame once every changed chunk is meshed. Old and new meshes cross-fade
    (overlapped dither) with one shared progress over the camera's travel. The next step waits for
    the fade to finish.
  - Neighbouring chunks share seams, so a cell's edge changes when its neighbour's level or load
    state changes. That is what opened the water-blue strips; this mode is not recommended.

### 1.2 Distant terrain (far nodes)

- **What:** beyond the loaded cells, out to `farRadius` (32 cells), a quadtree of nodes is built from
  the height and paint archives.
- **Selection:**
  - A node splits within `farVolumeDetail` × its size; that's 13 % inside the split distance and
    15 % beyond it for merging, so a node near the split doesn't flip back and forth.
  - Nodes over a loaded cell are left out; the cell draws itself.
- **Change:**
  - When the wanted node set changes, it swaps in once every new node is built.
  - The new and old nodes cross-fade overlapped (the new ones complete by the middle, then the old
    ones leave) over camera travel.
  - The travel is `lodTransitionFraction` (0.12) × the nearest changed node's split distance, or the
    distance the camera covers in `lodTransitionSeconds` (0.5 s) if larger.
  - A loaded cell may unload only under a far node that has finished fading in.
- **Edge with loaded cells:** one-cell nodes next to loaded cells are at 4 m. They close on the same
  face samples as the loaded cells' edge rings.

## 2. Trees (instanced object layers "Landscape forest", "Landscape forest edge")

### 2.1 Levels

| Level | What | Default switch distance |
|---|---|---|
| LOD0 | full mesh | up to `lod1Distance` 60 m |
| LOD1 | reduced mesh | 60 → `lod2Distance` 300 m |
| impostor | octahedral impostor (8×8 views, 128 px) | 300 m → `viewDistance` 900 m |

- **Per-tree distances:** `lodReferenceHeight` = 20 m scales every tree's switches by its LOD0
  height (down to 0.2×), so each tree switches at the same size on screen. Heights are measured from
  the prefab's mesh.

  | Tree | Height | LOD0 → LOD1 | LOD1 → impostor |
  |---|---|---|---|
  | big oaks | 20 m | 60 m | 300 m |
  | large oaks | 27 m | 60 m | 300 m (capped at 1×) |
  | medium oaks | 10.5 m | about 32 m | about 157 m |
  | small oaks | 5.7 m | about 17 m | about 85 m |

- **Per-tree jitter:** each placement's switch distance is offset by up to ±8 % (`InstanceLodJitter`,
  a hash of its position). Switches scatter through the forest instead of sweeping it as one front.
- **Chains** longer than 3 levels are cut to {LOD0, LOD1, last}.

### 2.2 How a tree changes level (distance-driven, all levels resident)

- **Resident:** all three levels are built at once per layer, so there is nothing to load at a switch.
- **Band:** each switch dissolves over a band centred on its distance. The band's half-width is the
  larger of:
  - `lodTransitionFraction` (0.12, scene setting "LOD Transition Width") × the switch distance ÷ 2;
  - half the distance the camera covers in `lodTransitionSeconds` (0.5 s), capped at half the switch.
- **Overlapped dither:** the incoming level is complete by the band's middle, then the outgoing one
  leaves. The whole tree changes as one unit, with a screen dither that TAA resolves.
- **Reversible:** a still camera holds a fade, and moving back runs it in reverse. No timer is involved.
- **Impostor appearance:**
  - Atlases are cooked with `TextureCook --alpha-fill`: alpha is each texel's covered share at every mip.
  - The impostor alpha test is the hashed threshold the leaves use. It is applied in the colour pass
    (`SampleObjectBaseColor`) and in the foliage depth and shadow pass (`PSShadowMain`); both must
    agree, or unpainted pixels show the background as white rims.
  - A surviving impostor pixel is made fully opaque.
  - Result at 300 m: crown brightness within ±0.026 of the mesh for all 20 species (was 0.02-0.11
    darker), with the crown's gaps kept.
- **Shadows** (a mid-distance change in its own right):
  - Meshes cast shadows to `shadowDistance` 200 m, fading over `shadowFadeWidth` 100 m.
  - Impostors cast into the far cascade to `farShadowDistance` 900 m.

### 2.3 Near cells ↔ far blocks (cell handover)

- **Near:** loaded cells' trees are drawn per near block of `nearObjectBlockCells` = 2 cells.
- **Far:** beyond them, far object blocks of 8 cells (`farObjectBlockCells`) draw the same placements
  as impostors, out to `farObjectRadius` (64 cells).
  - Past `farCanopyDistance` (2.2 km), forest is shown by canopy colour splatted onto the terrain.
  - Forest clusters (`farClusterDistance`, 3 km) are effectively off.
- **Handover in:** when a loaded cell's own trees are ready, the cell fades from far impostors to near
  trees, overlapped and per cell (an 11×11 grid of 3-bit progress).
- **Still timed:** the handover in runs for `lodTransitionSeconds` (0.5 s), not by distance.
- **Not faded at all:** handing a cell back to the far impostors when it unloads happens in one frame.
  Both sides draw the same tree as an impostor at that distance, but it is a swap.

## 3. Ground cover and small objects

| Layer | Range | Ends by | Notes |
|---|---|---|---|
| Procedural meadow grass | 120 m (`visibleRadius`, layer `viewDistance`) | plants shrink over the last 30 % (84-120 m) | levels at 10/20 m, grass-tile LODs |
| Procedural far grass | from 85 m (`innerRadius`, fades in over 25 m) to 200 m | shrink over last 25 % | sparse tufts; placements clumped by a 6 m noise so they form patches, not a dot grid |
| Landscape bushes (scan bushes) | 160 m | shrink over last 30 % | baked placements; no far version |
| Procedural meadow shrubs | 160 m | shrink over last 30 % | |
| Landscape props (bushes, rocks, logs, ferns) | 220 m | instanced bands 35/100 m | no far version |
| Procedural forest floor | 80 m | shrink fade | |
| Procedural forest ferns | 50 m | shrink fade | |

- **Grass tiles:** each tile picks its level by distance with `lodHysteresis`, and tiles cross-fade
  over `fadeDuration` (0.35 s, timed). There are about 4,500 grass tile level switches per km at
  100 m/s.
- **No far version:** objects with no far representation (bushes, props) appear and disappear at
  their range edge; the shrink fade is what hides it.

## 4. Settings in one place

| Setting | Where | Value | Drives |
|---|---|---|---|
| LOD Transition Width (`lodTransitionFraction`) | scene settings | 0.12 | tree band width, terrain fade width (fixed edges off), far node fade |
| LOD Transition (s) (`lodTransitionSeconds`) | scene settings | 0.5 | speed widening of every band; cell handover duration (timed) |
| LOD reference height | object layer (forest, forest edge) | 20 m | per-tree switch scaling |
| lod1/lod2/viewDistance | object layer | see above | switch distances |
| Fixed terrain cell edges | TerrainManager | on | §1.1 |
| volumeLod1/2/3Distance | TerrainManager | 160/320/640 | only with fixed edges off |
| visibleRadius, innerRadius, distanceFadeFraction | GrassField per layer | see §3 | ground cover ranges |

Environment overrides (A/B runs only):
- `ENGINE_TERRAIN_GEOMORPH=0`
- `ENGINE_FAR_FADE=0`
- `ENGINE_CELL_HANDOVER=0`
- `ENGINE_TAA=0`
- `ENGINE_VOLUME_TERRAIN_CHECK=1` (hole checker, slow)
- `ENGINE_TRANSITION_LOG=1`
- `ENGINE_TRACK_TREES="x,z;..."`
- `ENGINE_LOD_HEIGHT_LOG=1`

## 5. Diagnostics (`.local/routes/`)

- **`fly.py`:** a route flight with frame times and a transition summary.
  - `--capture-every/--capture-burst`, `--capture-frames`, `--render-mode 7` (Levels heat map:
    LOD0 blue, LOD1 red, impostor green, terrain grey by level), `--log`.
  - P / N / C in the window: pause, step one frame, save 10 frames.
- **`water_strips.py`:** finds terrain holes (water showing through) in captures.
- **`level_lineup.py`:** every species at LOD0 / LOD1 / impostor from identical cameras (LOD test scene).
- **`lodtest.py`, `track_trees.py`:** follow single trees through their switches, with per-frame state.
- **`cost_matrix.py`:** the same flight with each change undone, giving the milliseconds each costs.
- **LOD test scene:** `tools/build_lod_test_scene.py` + `.local/tests/LodTestBake.cpp` (both removed
  2026-12-03; in git history). Lanes, stands and a line-up of all 20 species on the demo terrain.

## 6. Known open problems

1. **Trees still visibly change at mid distance** (user, 2026-11-27, after the impostor fix). Not yet
   measured in motion. Candidates:
   - shadows fading 100-200 m;
   - wind sway stopping at the impostor;
   - impostor lighting from baked normals;
   - the LOD0→LOD1 switch for medium and small oaks (32 m and 17 m);
   - grass and bush shrink fades.
2. **Frame rate.**
   - The 25 m/s flight is at 21 ms (48 fps) and the 100 m/s flight at 23-24 ms, against the 80 fps
     goal. The frame is mostly CPU-limited (CPU about 22 ms, GPU about 14 ms).
   - Today's changes added about 4 ms in total. The impostor gaps cost about 3 ms; their trees behind
     now draw.
   - Per-change costs come from `cost_matrix.py`.
3. **Cell handover:** still timed going in, and a one-frame swap coming back out.
4. **Hillside dot-grid** repetition, older and not addressed.
5. **Ground cover ranges** are longer, so they cost more; whether they are worth it is open.
