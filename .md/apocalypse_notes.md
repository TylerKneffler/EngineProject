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

### Phase 5: atmosphere and tuning

Tune `ENVIRONMENT` against the look targets (dust haze, overcast, warm low sun; a second preset for the
clear overgrown look); performance pass on the 3 km Midtown loop with the setting's content (target 80 fps
while moving).

## Notes

- **Sets added 2026-12-04:** `Street` (NYC street models, placed from map data), `Ruins` (rubble and broken
  building pieces, example set pieces) and `Interiors` (furniture and fixtures by building use). Each has
  its tool (`tools/apocalypse_<set>.py`), a `pieces.json` (sizes, categories, placement) and its own
  ATTRIBUTION.md beside the assets. All three are shown in the test scene (`SET_ROWS`, `interior_rooms`).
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
