# Building impostors: plan

Plan of 2026-12-09. Goal: cheaper buildings at distance that **look the same, or close, as the buildings they stand
in for**, keep players behind windows visible (fair visibility), and are chosen by measurement, not by guess.

The approach: build a **review scene and controls first**. They show every representation of the same buildings
side by side, near and far, and switch the whole scene between "all stand-ins" and "none". Then try the candidate
stand-ins in it and pick by the numbers.

Background:
- [standin_visibility_research.md](standin_visibility_research.md): why stand-ins must block what the real
  building blocks (section 6: building design).
- [impostor_notes.md](impostor_notes.md): how the tree impostors work.
- `buildings_notes.md`: far meshes, far cards, interiors by view, fake interiors.

Branch: building work belongs on `terrain` (AGENTS.md, Git), merged into `main` from there.

## Contents

1. [Where things stand](#1-where-things-stand)
2. [Candidate representations](#2-candidate-representations)
3. [Controls](#3-controls)
4. [The review scene](#4-the-review-scene)
5. [Measuring "what works best"](#5-measuring-what-works-best)
6. [Stages](#6-stages)
7. [Decisions and open questions](#7-decisions-and-open-questions)

---

## 1. Where things stand

| Distance | Drawn as | Source |
|---|---|---|
| 0-150 m (`nearDistance`) | Kit modules, instanced; interiors within 400 m and in view | `BuildingAssembly` |
| 150-400 m (`levelDistance`) | Far mesh level 0: shell, floors and clear glass, 0.5 m simplification | `BuildingFarMeshes` |
| 400 m-1.5 km | Level 1 (1.5 m), then level 2 in distant cells (4 m, opaque glass) | `BuildingFarMeshes` |
| 1.5-6 km | Stand-in boxes from the archive's "Assembled buildings" layer | `TerrainManager` far blocks |
| past 5.5 km | "Far skyline" boxes | scene layer |

Also there: the kits' **far cards** (one quad per module, rendered straight on, alpha 0 through glass), render
mode 8 (far meshes green, stand-ins yellow, skyline magenta), the road test's "Kit row" and "Assembled row", and the
`LodCycle` / `LodReviewPanel` scripts that force levels for trees and terrain (not buildings).

Last bench (DX12, RTX 4090, before the 2026-12-08 walk fix, runs vary by about 3 ms): distant cells off 23.0 ms,
everything on 26.7-30.0 ms. Whether far buildings cost much now is **not known**: stage 0 measures it.

---

## 2. Candidate representations

Every candidate is drawn for the same buildings in the review scene. "Today" marks what exists.

| Id | Representation | Shape | Facade | Glass | Expected strength / weakness |
|---|---|---|---|---|---|
| **R0** | Kit modules (today) | exact | exact | clear + interior | The reference. Expensive. |
| **R1** | Far mesh level 0 (today) | 0.5 m | own materials | clear + floors | Close to R0. ~157k vertices per cell (median). |
| **R2** | Far mesh level 1 (today) | 1.5 m | own materials | clear + floors | |
| **R3** | Far mesh level 2 (today) | 4 m | own materials | opaque | ~720 vertices per building; hides players. |
| **R4** | **Facade shell** (new) | outline prisms, ~30-100 triangles | kit far-card atlas by the building's own module layout | alpha holes + depth-writing fake interior | Accurate windows, very cheap, shared textures. Loses proud trim unless kept. |
| **R5** | Box (today) | box | none / generic `BoxFacadeMapping` | none | Cheapest; inaccurate. |
| **R6** | Octahedral impostor per building (new, for comparison) | 3 quads | baked views | painted | Shows why picture impostors don't suit buildings: memory per unique building, flat depth, view jumps. Sealed buildings only, if at all. |
| **R7** | Octahedral impostor per block (new, optional) | 3 quads per 128 m cell | baked views of the cell | painted | Very cheap draws; worst parallax. Far skyline only, if at all. |

R4 is the expected winner (`standin_visibility_research.md`, section 6). R6 and R7 are in the plan so the review
scene shows the trade-off with evidence rather than argument; they can stop at one or two buildings.

### R4 facade shell, in short

- **Shape:** the building's outline simplified (the far-mesh simplifier) and drawn as stacked prisms, one per
  setback. Proud trim (cornices, stoops, crowns, all-trim tower modules) is kept as geometry only where leaving it
  out would move the silhouette by more than the tolerance (section 3).
- **Facade:** each wall's texture coordinates count bays across and storeys up. A per-building module table (ground
  row, repeating middle row, top row per wall; a few hundred bytes) maps (bay, storey) to a module and its cell in
  the kit's far-card atlas. This extends `BoxFacadeMapping` (`ObjectVertex.hlsli`) from a generic tiled facade to
  the real layout.
- **Materials:** cards gain normal and roughness atlases, so shading and sun glints match the mesh levels.
- **Glass:** alpha 0 in the cards. Behind it, the fake interior writes its room depth (`SV_DepthLessEqual`,
  reverse-Z) at the real storey heights, so a player in the room is visible.
- **Bake:** with the far meshes (`BuildingFarMeshKey`, a new revision), per building from its record and kit.

---

## 3. Controls

Every control is a property shown in the inspector and saved with the scene or project (editor-first rule,
AGENTS.md). `ENGINE_*` variables only override them for A/B runs.

### Per scene: `BuildingFarMeshes` (new "Stand-ins" section)

| Property | Default | What it does |
|---|---|---|
| `standInMode` | Auto | Auto (by distance) or a forced representation R0-R7 for every building (review only) |
| `shellDistance` | 1,500 m | Where R4 replaces level 2 (or the boxes) |
| `shellReplacesLevel2` | off | Off: R4 only replaces the 1.5-6 km boxes. On: it replaces level 2 as well |
| `shellMaxDistance` | 6,000 m | Where R4 ends (Far skyline beyond) |
| `silhouetteTolerancePixels` | 1 | Allowed silhouette error at the maximum zoom; drives trim keep and outline simplification |
| `shellOutlineCell` | 4 m | Outline simplification cell (overridden down by the tolerance) |
| `setbackMergeHeight` | 3 m | Setbacks closer than this merge into one prism |
| `trimKeepDepth` | 0.5 m | Trim standing out more than this stays geometry (when the tolerance needs it) |
| `glassMode` | DepthInterior | Opaque, Holes, FakeInterior (today's), DepthInterior (writes room depth) |
| `interiorFurniture` | ColourOnly | ColourOnly, LayoutDepth, None (`standin_visibility_research.md` 6.3) |
| `shellCastsShadows` | on | R4 casts sun shadows (distant cells cast none today) |
| `standInCrossfadeMetres` | 50 m | Dither crossfade width at each switch |
| `cardNormals` | on | Use the cards' normal and roughness atlases |
| `brightnessMatch` | 1.0 | Brightness factor on R4 (should stay 1.0; a tool for finding mismatches, not a fix) |

### Per kit (`kit.json`)

| Field | Default | What it does |
|---|---|---|
| `farCardPixelsPerMetre` | 8 | Card atlas resolution (sized from the maximum zoom, section 7) |
| `farCardNormals` | true | Bake normal and roughness cards |

### For R6 and R7 (comparison impostors)

Grid (4-16), frame (64-256 px), depth atlas on/off, `singleViewDistance` (today the trees' constant 600 m in
`ObjectVertex.hlsli`; becomes a material property), blend sharpness (today a constant 4th power).

### Project

| Setting | Default | What it does |
|---|---|---|
| `maximumZoom` | 8x (to decide) | Sizes atlases and the silhouette tolerance; also sets the review scene's zoom views |

### Review-only

- **Representation override**, like `Rendering::ReviewLodPosition` for trees: a `BuildingReview` script sets
  `standInMode` for the whole scene. Keys: `1`-`8` pick R0-R7, `T` toggles "real (R0/R1) vs the stand-in under
  test", `D` cycles the saved viewpoints, `Z` cycles zoom 1x / 4x / 8x.
- **Panel** (like `LodReviewPanel`): the current mode, frame time (CPU, GPU), vertices, draws and texture memory
  for buildings, updated live.
- Render mode 8 gains a colour for R4 (and R6/R7).

---

## 4. The review scene

`Scenes/Buildings/building_impostor_review.scene`, built by a tool (`tools/build_building_review_scene.py`). The
result is ordinary scene data the editor shows and edits.

### Layout

- **Lineup rows.** One row per representation (R0-R7), each with the same set of buildings: one per kit
  (tenement, brownstone, cast-iron loft, the office and glass towers, art deco tower) plus one box-only building.
  A label board at each row's start. Rows 60 m apart on flat ground, so each row can be seen alone up close.
- **Distance lane.** The same set again, as a single row, at 30 m, 150 m, 400 m, 1.5 km and 4 km from a fixed
  camera along one line. With the override, each copy shows any representation at its real distance.
- **Window mannequins.** A standing and a crouching mannequin behind a window on two storeys of each building,
  for the visibility check (section 5).
- **Ground and light.** The road test's sun, sky and fog settings, so the look matches the city.

### Saved viewpoints

`Close` (30 m), `Street` (150 m), `Mid` (400 m), `Far` (1.5 km), `VeryFar` (4 km), each at 1x and at the maximum
zoom, plus `Lineup` (looking down the rows).

### Whole-city A/B

The same override in `Scenes/Roads/road_test.scene` view "City excerpt" (and the Manhattan scene): `standInMode`
forced to R1 everywhere ("none": every building as its most detailed far mesh, R0 within 150 m) against Auto with R4
("all stand-ins"). R0 everywhere is not offered for the whole city (thousands of kit buildings with interiors);
inside 1.5 km at most.

Dev PC note: the whole-city R1 mode is heavy. Run it on the game PC, or limit it with `shellMaxDistance`.

---

## 5. Measuring "what works best"

Every run uses the same viewpoints, captured with `GameBackendCapture --backend vulkan` (the `/capture` skill).
`tools/building_standin_compare.py` turns them into a contact sheet (rows: representation, columns: viewpoint and
zoom) and a table of the numbers below. Each candidate is compared against R0 (near) or R1 (far) at the same
viewpoint.

| Measure | How | Pass |
|---|---|---|
| **Colour** | Mean and 95th-percentile colour difference over each building's pixels (an object-ID mask) | Mean under 3 % at the switch distance |
| **Silhouette** | Overlap of the building masks (intersection over union) | 98 % or more at the switch distance, maximum zoom |
| **Windows** | Window centres found in both images (glass mask), position error in pixels | Under 1 px at maximum zoom |
| **Visibility** | Share of each mannequin's pixels visible | Within 5 % of R0 at every distance and zoom |
| **Switch pop** | Colour difference between the frames just before and after a switch, on a slow dolly | Under the colour pass |
| **Cost** | GPU and CPU ms for buildings, vertices, draws, texture and buffer memory, bake time, disk | Reported; decides R4 vs level 2 |

Every number written to the notes names the GPU (AGENTS.md).

---

## 6. Stages

Each stage ends with something to look at in the review scene.

| # | Stage | Delivers | Checked by |
|---|---|---|---|
| 0 | **Measure today's far levels** on the city walk: GPU time, vertices and draws per level; distant cells on vs off | Whether level 2 is worth replacing (sets `shellReplacesLevel2`'s default) | Bench numbers in buildings_notes.md |
| 1 | **Review scene + override with today's representations** (R0, R1, R2, R3, R5): `standInMode`, the `BuildingReview` script and panel, the scene tool, viewpoints, mannequins | Today's levels side by side near and far, and the whole-city A/B | Contact sheet of R0-R3, R5 |
| 2 | **Compare tool** (`building_standin_compare.py`): masks, the section 5 measures, contact sheet | Today's levels scored; the baseline every new candidate is held to | Numbers for R1-R3, R5 vs R0 |
| 3 | **R4 shape**: outline prisms, setbacks, trim keep, bake into the far-mesh cache; flat colour per wall | R4 silhouettes in the lineup | Silhouette and cost |
| 4 | **R4 facade**: module table export, the shader lookup into the far-card atlas, card normals and roughness | R4 looking like the building | Colour and window measures |
| 5 | **R4 glass**: depth-writing fake interior (also replaces level 2's opaque glass) | Mannequins visible behind R4 and R3 | Visibility measure |
| 6 | **R6 (and R7 if wanted)**: the octahedral bake applied to one or two buildings (and one cell) | The picture-impostor comparison | All measures, including memory |
| 7 | **Tuning in the review scene**: switch distances, tolerance, atlas resolution, crossfade | The defaults, chosen from the numbers | Contact sheet + table |
| 8 | **Roll out**: R4 replaces the 1.5-6 km boxes (and level 2 if stage 0 and 7 say so) for all kits; Far skyline stays boxes or gets R4 | The city with stand-ins | Whole-city A/B, walk bench, `TestFarMeshFloors` and a new R4 test |

Stages 1-2 need no new stand-in code. They show today's levels up close and far, and give the baseline. Stages 3-5
build R4 one property at a time, each measured.

Tests to add: R4 bake round-trip (shell triangles, module table, cache key), the module-table lookup on a known
layout, `standInMode` saved and undone in the editor, and the mannequin visibility in `TestInteriorVisibility`.

---

## 7. Decisions and open questions

- **Maximum zoom** (project setting): sets atlas sizes, the silhouette tolerance and the review scene's zoom
  views. At 8x, a 100 m tower at 1.5 km is about 500 px tall and a 1.5 m window about 7.5 px wide; at
  `farCardPixelsPerMetre` 8 a card holds about 12 px across that window.
- **First-pass scope:** R4 for the 1.5-6 km boxes only, or level 2 as well (stage 0 decides).
- **Fake furniture:** ColourOnly to start (never hides a player); LayoutDepth later if needed.
- **R6/R7 depth:** stop at one building and one cell unless the numbers surprise.
- **Hero buildings** (Empire State, Chrysler crowns): R4 can't show a spire or crown. Keep level 2 or a hand-made
  far mesh for them (a per-building `keepFarMesh` flag).
- **Ruined buildings** (apocalypse): R4 needs the damaged outline and missing storeys from the damage state; until
  then ruined buildings keep level 2.
