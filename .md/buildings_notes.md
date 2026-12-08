# Buildings: facade kits

Research and design for city stage 6 ("Facade kits", `.md/todo.md`): how Manhattan's buildings are put together,
the palettes the kits come from, how kit pieces are cut and named, how a building is assembled from them by the
generator and by hand, and what the editor needs. Started 2026-12-01. Open work is in `todo.md`.

## How Manhattan's buildings are built (research)

Every pre-1940 facade in the city follows the same three-part order (base, shaft, capital), and most post-war ones
keep a base and a top. That order is what the kits cut along:

- **Base:** the ground floor (and in row houses the basement or "garden" level below it). It meets the street,
  so it holds everything that differs from building to building: shopfronts, entrances, stoops and steps up to a
  raised first floor, areaways (sunken light wells behind railings), loading platforms, garage doors, signs.
- **Shaft:** the repeated middle floors: the same window bay over and over, the part that repeats most.
- **Top:** the last floor and the crown: a projecting cornice (pressed metal or wood with brackets on walk-ups and
  row houses, stone on larger buildings), a parapet, or on towers setbacks and an ornamented crown. Flat roofs
  carry water tanks on steel legs, stair and elevator bulkheads, chimneys and later AC units.

Horizontally a facade is a row of **bays** (one window wide), ended by corners or pilasters, set on a lot
frontage: 25 ft (7.6 m) standard lots, 16-20 ft (4.9-6.1 m) row-house lots, wider assembled lots for later
buildings. Party walls (shared with the neighbour) are blind brick.

### Building types (the kits) and where they stand

| Kit | Era, height | Where (most of) | Base | Shaft | Top | Materials |
|---|---|---|---|---|---|---|
| Brick tenement walk-up | 1865-1930; 4-6 floors; 25 ft lot, 4-5 bays | Lower East Side, East Village, Hell's Kitchen, Harlem, Yorkville, Little Italy | shops with a central residential entrance 2-4 steps up; or raised first floor | punched windows, stone lintels and sills, iron fire escape on the front | pressed-metal bracketed cornice | red, brown or buff brick; brownstone or limestone trim |
| Brownstone / row house | 1840-1900; 3-5 floors; 16-25 ft, 3 bays | Upper West Side side streets, Harlem, Chelsea, Greenwich Village, Murray Hill | garden level half below the street behind an areaway, high stoop (8-12 steps) to a parlour floor 1.5-1.8 m up | tall parlour windows, then shorter upper windows with hoods | wood or metal cornice | brownstone (brown sandstone), some brick with stone trim |
| Pre-war elevator apartment | 1905-1940; 7-16 floors | Upper West and East Sides, Washington Heights, Inwood, Riverside Drive | 1-3 floor rusticated limestone base, central entrance with canopy | brick shaft, paired windows | stone cornice or parapet, sometimes a penthouse | tan or red brick over limestone |
| Cast-iron / loft | 1850-1910; 5-12 floors, tall floors (4-4.5 m) | SoHo, Tribeca, NoHo, Flatiron, Ladies' Mile | storefronts between iron columns, raised loading platforms with steps and vault lights | large windows between columns or pilasters, entablature bands | heavy cornice | painted cast iron (cream, grey, white), stone, dark brick |
| Shopfront ground floors | any | everywhere on avenues | (a base palette, not a whole kit) | - | - | glass, painted wood, metal roll-down gates, sign bands, awnings |
| Art deco tower | 1920-1940; 15-80 floors | Midtown, Downtown, Garment District | 2-4 floor stone base | vertical piers with recessed spandrels | setbacks and an ornamented crown | buff brick, limestone, terracotta |
| Post-war brick | 1945-1980; 6-35 floors | Upper East Side avenues, Lower East Side (projects), Kips Bay, Stuyvesant Town | recessed glass lobby, plain base | punched or ribbon windows, balconies | flat parapet | white, tan or red brick |
| Glass curtain wall | 1960+, mostly 1980+; 8-100 floors | Midtown, Financial District, Hudson Yards, avenues | glass lobby podium | mullion grid, spandrel glass | flat or mechanical screen | glass, aluminium, steel |
| Institutional / religious | any | spread | entrances with steps | tall arched windows | towers, gables | stone, brick |
| Industrial / garage | 1900-1970 | West Side, Chelsea, Hudson Square, Harlem River edge | roll-up doors, loading docks | concrete frame with ribbon or factory sash windows | parapet | concrete, brick |

Counts from the records (stage 4): walk-ups of 1900-1939 with 4-6 floors are a quarter of the island (9,735
buildings), so the tenement kit comes first; with the row houses and lofts the first three kits cover more than
half of the low-rise city.

### Area palettes

A kit's look shifts with the neighbourhood: the kit is the same set of pieces, the palette chooses among their
variants and colours.

| Area | Kits, most common first | Colours and details |
|---|---|---|
| Lower East Side, East Village | tenement, post-war brick (projects) | red and brown brick, fire escapes on every front, shops on most ground floors |
| Harlem | brownstone, tenement, pre-war apartment | brownstone and red brick; stoops; brick tenements on the avenues |
| Upper West Side | brownstone (side streets), pre-war apartment (avenues, Riverside Drive, West End Avenue) | brownstone and limestone; buff brick |
| Upper East Side | row houses, pre-war apartment, post-war brick (avenues) | limestone, white brick, awnings |
| SoHo, Tribeca | cast-iron / loft | cream and grey cast iron, dark brick, loading platforms |
| Midtown | glass, art deco, shopfronts | glass and limestone |
| Hell's Kitchen, Chelsea | tenement, row houses, industrial | red brick, fire escapes, garages |

The generator picks kit and variants from the record (class, year, floors, historic district) and the area,
seeded by the building's BIN so a building always comes out the same; the editor can override both.

### Towers: references (2026-12-01)

What the glass tower kits are drawn from (web research, sources below):

- **Curtain wall:** a non-load-bearing skin hung from the floor slabs, carrying only its own weight and the
  wind. Lever House (1952, SOM) was the city's first true curtain-wall skyscraper after the UN Secretariat:
  green heat-absorbing glass and stainless steel on all four sides of the slab, with opaque spandrel bands.
- **Seagram Building (1958, Mies):** bronze-tinted glass between equally spaced bronze I-beam mullions that run
  the full height (mostly for the look), set back from Park Avenue behind a plaza. The model for the 1961
  zoning code, which favoured the tower in a plaza (sheer towers on up to 40 % of the lot, height bonuses for
  open space). 1960s-70s offices followed: tinted glass (grey at 270 Park, brown at 1 Battery Park Plaza),
  dark mullions, fixed windows; CBS "Black Rock" alternates 5 ft granite piers with dark glass bays.
- **1916 zoning:** setbacks from the street with a tower of unlimited height over a quarter of the lot gave the
  stepped "wedding cake" massing of the 1920s-50s (the art deco kit, not glass).
- **Contemporary (One WTC, Hudson Yards, One Vanderbilt):** unitized glass, near-flush mullions, silver-blue
  reflective glass. One WTC's shaft uses 5 ft x 13 ft 4 in (1.52 x 4.06 m) insulated units spanning the full
  floor-to-floor height; its base is stainless slats behind vertical glass fins. One Vanderbilt has fluted
  terracotta spandrels, a bronze podium and 14-20 ft floors. Office floor-to-floor heights run about 4.0-4.15 m
  (Broadgate Tower's 1.5 x 4.15 m module), up to 5 m in premium towers.
- **Residential towers (432 Park, most new condos):** window walls set between the floor slabs, the slab
  edges showing as a band on every floor; floors lower than offices (about 10-11 ft, not verified).

Kits from these: **modernist slab** (bronze glass, deep bronze fins, opaque spandrels, tall lobby, on a
plaza), **contemporary tower** (flush 1.52 x 4.06 m silver-blue units, a 9 m glass lobby, podium and setback
tower), **residential window wall** (grey glass between exposed concrete slab edges, 3.2 m floors).

Sources: [Lever House](https://wikipedia.com/wiki/Lever_House),
[Seagram Building](https://www.wikiwand.com/en/Seagram_Building),
[Seagram vs Lever House](https://buildingsdb.com/compare/seagram-building-NY-vs-lever-house-NY/),
[1916 Zoning Resolution](https://www.wikiwand.com/en/articles/1916_Zoning_Resolution),
[1961 Zoning Resolution](https://www.wikiwand.com/en/articles/1961_Zoning_Resolution),
[Skyscraper Museum: impact of 1961 zoning](https://skyscraper.org/skyline/fourth-era-impact-of-1961-zoning/),
[Architectural Record: One World Trade Center](https://www.architecturalrecord.com/articles/7991-one-world-trade-center),
[One Vanderbilt](https://en.wikipedia.org/wiki/One_Vanderbilt),
[432 Park Avenue](https://Www.wikipedia.org/wiki/432_Park_Avenue),
[CBS Building](https://en.Wikipedia.com/wiki/CBS_Building),
[Broadgate Tower curtain wall module](https://www.archiexpo.com/prod/josef-gartner/product-58213-387670.html),
[WBDG: curtain walls](https://wbdg.org/node/396).

## Kit pieces (modules)

A module is a mesh on the kit's grid, made so neighbours meet without seams:

- **Frame:** x across the facade from 0 to the bay width, y up from the floor line, z out of the wall (the
  facade plane is z = 0; the wall body runs to z = -0.35). Pivot at the bottom left of the facade plane.
  Placed with a yaw that turns +z to the street and +x along the footprint edge; scaled along x to fit the edge
  exactly (bays stretch up to about 15 %, else the bay count changes).
- **Grid per kit:** bay width and floor heights (ground floor, typical floor, top floor, crown) in `kit.json`.
- **Roles** (what the assembler asks for):

| Role | What | Examples |
|---|---|---|
| `ground.entrance` | the building's way in, with the steps up to its first floor | tenement door 3 steps up, brownstone stoop, loft platform steps |
| `ground.shop` | a shopfront bay | glass, bulkhead, sign band |
| `ground.window` | a residential ground-floor window (raised, or over an areaway) | |
| `ground.garage` | a vehicle door | (industrial) |
| `basement.*` | the garden level below a raised first floor | brownstone areaway window |
| `floor.window` | the repeated window bay | |
| `floor.blind` | wall without openings | party walls, filler |
| `top.window` | the last floor's window, where it differs | attic or arched windows |
| `crown.cornice`, `crown.parapet` | the crown along the top of a facade | bracketed cornice |
| `roof.*` | props on the roof | water tank, bulkhead, chimney |
| `overlay.*` | pieces laid over a bay | fire escape, awning, sign, AC unit |

- **Why the ground floor is its own set:** its height differs (shops 3.6-4.5 m, typical floors 3.0-3.5 m), its
  floor may sit above the street (tenements 0.5-0.8 m, row houses 1.5-1.8 m, loft platforms 0.9 m), and the steps
  up to it stand out on the sidewalk, so entrance pieces carry their own stairs, cheek walls and railings sized to
  the raise. The kit says how high its first floor sits; the assembler raises everything above the base by it.

Materials: the first kits are vertex-coloured on one material (blockout quality, like the boxes); textures,
material slots per part (glass, frames, trim, brick) and a lean static vertex (stage 5) come after the grammar is
settled. Hand-made modules replace generated ones by name in the kit's folder.

## Assets

```
Engine/Core/Assets/Buildings/
  Materials/              shared materials (kit_vertex.material now; brick, stone, glass, iron later)
  Kits/<Kit>/kit.json     the kit: grid, roles -> modules with weights, colour variants, first-floor raise
  Kits/<Kit>/Modules/     the kit's module meshes (<role>_<variant>.mesh)
  Props/Roof/             water tanks, bulkheads, chimneys shared by kits
  FloorKits/<Kit>/floorkit.json   a floor kit (modular interiors): layout, rooms or items, props
  FloorKits/Pieces/       the partition and door every floor kit builds walls from
  FloorKits/Props/        furniture shared by the floor kits
```

`tools/building_kit.py` writes the generated kits; it also holds the assembler (footprint, floors, kit, seed ->
module placements), the reference for the engine-side one.

## Putting a building together

1. **Generated (the city):** for each record: kit and palette from the record and area; each footprint edge
   becomes a facade (street fronts get the full kit, party walls blind, rear walls plain windows); bays fitted to
   the edge; the ground floor gets one entrance bay (kit rule: centre for tenements, one side for row houses),
   shops on commercial lots, windows otherwise; middle floors repeat, the top floor and crown close it; roof props
   by seed. The result is a list of module placements.
2. **By hand (now):** the generator writes each building as a prefab (`Assets/Buildings/Prefabs/<Kit>/`, an
   object per module under the building's root) and scenes place instances of it. Open a prefab in the editor
   to move a module, swap its mesh for another of the kit's, delete or duplicate it; every placed instance
   follows. Re-running the generator keeps a prefab edited by hand (it compares the file with the hash in
   `Prefabs/generated.json`) and only rewrites the ones it still owns. A fixed prefab fits one frontage and is
   an object per module, so this suits templates and hero buildings, not 45,000 lots; for those see 3.
3. **Variations of one building (done 2026-12-01):** a `BuildingKit` component on the building's root holds
   slots of layers; a layer is a set of the building's own child objects (a group of window bays in white
   sashes, a scaffold, wall lamps, a ladder: any custom object placed under the prefab). Each slot shows one
   layer and hides its others; objects in no layer always show; an empty layer is "none". The choice is a
   layer or "by placement" (position and seed), so one prefab placed many times varies on its own. Make a
   variation by dragging objects from the Hierarchy onto a layer or onto "New layer" in its inspector (a
   parent brings its children; lock the inspector to drag a multi-selection). Hidden objects do not draw
   and shown ones share meshes, so variations still draw instanced; a placed copy's choices are prefab
   overrides.
4. **Assembled by the engine (2026-12-02):** a `BuildingAssembly` component
   (`Engine/Core/Components/Buildings`) holds a building's settings only: kit (`kit.json`), frontage, depth,
   floors, seed, ground bays, podium and setback (a second tier), extra (scaffolding, wall lamps, antenna), the option
   per role (or by seed) and per-bay overrides. `AssembleBuilding` (BuildingAssembler.h, a port of
   `assemble` / `assemble_tower`; roof props use the engine's own random sequence, not Python's) lays the
   modules out live (since 2026-12-03 one path for every building: a rectangle is laid as its four-edge
   outline, `BuildingOutlineSpec`, so `assemble` / `assemble_tower` in tools/building_kit.py are no longer
   the reference: party walls are plain wall, not bays; roofs are the outline's triangles); each distinct module mesh is one instanced draw per distance level (the kit's `lods`,
   GPU-selected bands; "" hides a level) plus its glass part. In a running scene the draws are shared prefab
   parts, so every assembled building using a module draws it together; in the editor each building keeps
   runtime objects under it. A bay is (face, column, floor): faces 0 front, 1 right, 2 back, 3 left (a setback
   tower's upper block 4-7), floor 0 the ground floor, the crown on the floor above the top one; an override
   gives the bay any module of the kit, or removes it (overlays over the bay stay). `kit.json` now lists the
   shared `props` and the option `slots` names. Sample: road test scene, "Assembled row" (Kit row's south
   side), views "Assembled row street" / "aerial". Test: `.local/tests/BuildingAssemblyTests.cpp`.
5. **Scene View building tool (2026-12-02):** select an assembled building, press B (or "Edit building"):
   bays are outlined on the facades; click one (Shift: its column, Ctrl: its floor) and pick its module from
   the kit palette at the right, Remove or reset it, or put the entrance there; Delete removes the selected
   bays. Changes are bay overrides and the entrance column on the component (undo, save, reload).
   Overlays (each kit's `overlayChoices`: fire escape, awning, sign board, scaffolding, wall lamp) are laid on
   the selected bays from the palette; the entrance can be dragged along the ground floor.
   **Outline mode (O, or the button over "Edit building"; 2026-12-03):** the building's tiers drawn on the
   ground and at their first floor, edges coloured by kind (street orange, rear blue, party grey), points
   and the middles of edges as handles. Drag a point to move it (cm-rounded); drag an edge's middle to add a
   point there; click an edge to select it and set its kind (street: the kit's full facade, rear: windows,
   party: blind) or a point to type its position; Delete removes the selected point (the two edges become
   one, a street edge wins; removing edge 0's first point keeps the merged edge the front). The palette sets
   the floors, each tier's first floor (between its neighbours'), adds a tier above the top one (its outline
   moved in 3 m, from halfway up what is left) or removes one, and draws a tier's outline anew (click its
   points, the first two the front edge; click the first point or Enter closes it, Delete takes the last one
   back, Esc stops). A rectangle building becomes its outline at its first edit (`MakeOutline`: the same
   tiers the assembler laid, podium and setback a second tier, side windows as rear edges; the building does
   not change). Bay overrides and overlays follow their edges when points come and go (an edge's own are
   dropped when it merges, a redrawn tier's all). Courts are shown, not edited. One undo step per edit
   (a drag is one).
6. **Next: pieces, outlines and hollow shells (plan, 2026-12-02):** kits become wall, corner, crown,
   ground and roof pieces that flex in length, assembled on any flat-faced outline as hollow shells with
   optional interiors (floors, a stair/elevator core, modular interior pieces). The plan and steps are in
   todo.md "Buildings: pieces, outlines and hollow shells".
7. **By hand (tooling to build):**
   - Building tool, rest: courts in the outline mode; "make this edge the front"; snapping points to
     neighbours' outlines.
   - Kit authoring: a kit browser (pieces by role with thumbnails), and snapping hand-placed pieces to a
     building's bay grid (stage 9).
   - "Extract building to prefab" (stage 8): the assembled building as editable objects, for enterable
     buildings.

## Streaming with the cells (2026-12-03)

The city's assembled buildings are data filed by terrain cell, not scene objects: a building archive
(`TerrainManager::buildingArchive`, `world.buildings`, BuildingArchive.h) holds each cell's buildings as
their BuildingAssembly settings, placed in the cell's frame. A cell that loads makes its buildings'
objects under it (the engine assembles them; in play every building's modules draw as shared prefab
parts) and they go with it when it unloads, so only the loaded rings' buildings exist (the densest
7 x 7 window: 1,825). A building is filed in the cell under its footprint centre.

Beyond the loaded cells a building is its blockout box, drawn by the far blocks: the boxes of assembled
buildings sit in the object archive's "Assembled buildings" layer, whose `drawNear` is off, so the loaded
cells do not draw them (the assembled building stands there) but keep their colliders (a shell building
has no colliders of its own).

Towers in the scene's always-loaded "Skyline buildings" layer (over 60 m) are assembled too since
2026-12-07 (their boxes looked flat, and `city_kit_test`'s module towers on those lots popped in with
their cells: no stand-in, `farObjects` off). A tower's box now stands in twice: in the archive's
"Assembled buildings" layer (cell under the box centre; far blocks out to `farObjectRadius` 48 cells, about
6 km) and in the scene layer "Far skyline", which draws only past `TerrainObjectLayer::minimumDistance`
(5,500 m, a per-block CPU skip in both passes, `SceneRendering.cpp`). Both copies use the archive's yaw and
height steps so where both draw they coincide. 391 skyline boxes are not assembled (no kit fits) and stay in
"Skyline buildings". `--keep-skyline` leaves the towers boxes.

### Far meshes (`BuildingFarMeshes`, 2026-12-07)

- **Shell only.** A building's baked far levels hold its shell, without interior or core pieces (roles
  `interior*` and `core*` except `core.top`). Blend (glass) materials are merged as opaque dark glass
  (`glassColour`); Mask materials keep their own surface.
- **Floors behind clear glass (2026-12-08, user: "keep flooring and transparent glass but don't show interior
  objects"):** a building with an interior keeps its `interior.floor` slabs and its clear glass (the kit's
  `clearGlassMaterial`, unsimplified, its own surface) in the levels below `floorLevels` (2: levels 0 and 1,
  the loaded cells), so its floors show through the windows past `nearDistance` as they do nearer. No
  furniture, partitions or cores. The last level (distant cells, 4 m cells would fuse the slabs) and
  buildings without an interior keep the opaque glass. Cache key revision 3 (and `floorLevels`): every far
  mesh bakes again. Test: a 5-storey tenement's level 0 gains 770 m2 of floors and 344 clear-glass
  triangles, 3,730 -> 4,110 triangles (`TestFarMeshFloors`). There are three levels (sample distance /
  simplification cell): 200 m / 0.5 m, 600 m / 1.5 m, 1,500 m / 4 m. The cache key is revision 2 and
  includes the glass colour. The furnished bake reached 1.8M vertices per cell at level 1 (9M at level 0)
  and showed as spikes and twisted towers.
- **Bake** (apocalypse, RTX 4090 PC, 168 s): 2,727 cell files, 39,648 buildings, 2.2 GB. Vertices per
  cell:

  | Level | Median | p90 | Max |
  |---|---|---|---|
  | 0 | 157k | — | 583k |
  | 1 | 44k | — | 153k |
  | 2 | 11k | 21k | 37k |

  Per building that is about 3k vertices at level 1 and about 720 at level 2. A merged cell splits into
  objects of at most `mergeVertexLimit` (1M) vertices.
- **Loaded cells:** a building past `nearDistance` (150 m) draws its far mesh; cells past `levelDistance`
  (400 m) use level 1.
- **Distant cells:** archive cells within `distantDistance` (1,500 m) that are not loaded, or loaded but
  not yet settled, draw their buildings' last level. The objects sit under the runtime "Distant buildings
  root", and `TerrainManager::SetFarStandInsCovered` hides that cell's stand-in boxes. When a cell is
  released, its boxes come back before the mesh goes. `ENGINE_FAR_BUILDINGS_DISTANT=0` turns this off for
  A/B runs.
- **Shadows:** only levels below `shadowLevels` (1) cast; distant cells never do.
- **Bug fixed:** geometry installed through `Mesh::SetTerrainGeometry` gets no GPU buffer until
  `CreateBuffer(factory)` is called, and draws without a vertex buffer are skipped. Until 2026-12-07 no
  opaque far mesh ever drew; only the glass did. `AddFarObject` now creates the buffers the same way the
  distant terrain nodes do.
- **Checking:** render mode 8 (Buildings) shows far meshes green, stand-ins yellow, minimum-distance
  layers magenta and anything untagged grey.
- **Benches** (DX12, RTX 4090, 1920x1080, 1,800 frames; repeated runs vary by about 3 ms):

  | Setting | Walk median | Shadow triangles |
  |---|---|---|
  | Far meshes off (`ENGINE_FAR_BUILDINGS=0`) | 61.8 ms | 18.9M |
  | Distant off | 23.0 ms | 4.0M |
  | Everything on | 26.7-30.0 ms | 6.5M |

  "Midtown high loop" (the walk's spline at 200 m, 40 m/s) runs at 25.1 ms. The rest of the frame is the
  assembled towers and interiors nearer than 150 m: shadow recording takes about 10 ms. The walk measured
  10.6 ms before the towers were assembled.
- **Walk fix (2026-12-08, DX12, RTX 4090):** the 26-30 ms above was interior churn, not far meshes or
  shadows. A tower's floor window (`BuildingAssembly::FloorsWithin`) shrank with the camera's side distance,
  so walking past rebuilt its colliders (walls of the whole tower, up to 1M triangles) and its doors every few
  metres; `BuildDoors` also spawned every door again beside the old objects. Now the window is a height band,
  walls collide only on its floors, colliders and interior doors stay within `colliderHeight` (12 m) of the
  camera, and unchanged doors stay. Walk 13.7-14.4 ms median (p95 33-35), high loop 13.8-15.0 ms.
- **Walk p95 (2026-12-08, DX12, RTX 4090, 1,800 frames):** 33-35 -> 17.8-18.0 ms, median 14.0 -> 11.8-12.0.
  The spikes were scene-thread work in single frames:
  - far-mesh GPU buffers (up to 43 ms a cell): made on the merge job (`CreateStaticVertexBuffer` /
    `CreateStaticIndexBuffer`, DX12; `ENGINE_FAR_BUILDINGS_WORKER_BUFFERS=0` makes them on the frame);
  - interior collider meshes (up to 26 ms): prepared on the collider job;
  - a tower's parts at its near switch (5-16 ms): the shell's part list (`ShellParts`) is made on the
    placements' job; floor blocks hold `floorsPerBlock` (4) floors, which cut the draw setup 6.1 -> 2.6 ms;
  - collider-floor and door-distance changes redrew every furnishing: now they only spawn and remove
    objects (`BuildStreamObjects`); the furnishings redraw only when the furnished floors change;
  - door objects spawn within their own budget, `doorSpawnBudgetMs` (scene setting, 1 ms), not the 4 ms
    build budget (they draw nothing: the building draws the leaves).
  What is left is in todo.md (shadow refreshes, cell unloads, furnishing part lists).
- **Cache keys:** `BuildingFarMeshKey` hashes the building's serialized record. A property that only matters
  while running near the building goes in the key's leave-out list (`colliderHeight` and `floorsPerBlock`
  today), or adding it rebakes every cell.
- **High route:** `tools/build_city_blockout.py` `ROUTE_VARIANTS` adds "Midtown high loop" with its path
  camera, which does not take over on play. Bench it with `--route "Midtown high loop" --route-speed 40`.

Editing: a streamed building is edited like any other (inspector, building tool); when its cell unloads
or the scene is saved, a cell whose buildings changed (edited, moved, deleted, added under the cell)
writes `<cellDataDirectory>/<x>_<z>.buildings`, which then wins over the archive. Rewriting the archive
(`tools/city_building_archive.py`) does not touch those files.

## Floor kits (modular interiors, 2026-12-03)

A building with the Modular interior (`BuildingAssembly::interior` 3) gets floors and the stair core as with
"Floors + core", and each floor furnished from a floor kit: the ground floor's and the floors' above. Which
ones follows the facade kit's land use (`kit.json` "floorKits": ground, upper), or the building's own
choice (`groundFloorKit`, `floorKit`).

| Floor kit | Layout | What it lays |
|---|---|---|
| Apartments | corridor | bedroom, living room, kitchen, bathroom |
| Offices | corridor | office, meeting room, storage |
| Open office | open | reception at the core, planters along the front, rows of desk pairs |
| Shop | open | counter by the core, display tables along the front, rows of shelves |
| Lobby | open | reception at the core, benches along the front, a few planters |
| Office tower (2026-12-07) | open, with rooms | meeting rooms, restrooms, offices, pantry behind the core line; desks and cubicles in front; elevators ("Default interiors") |
| Tower lobby (2026-12-07) | open | reception, elevators, benches, lounge seating, planters |

Walls are two pieces: a unit partition (stretched to any length and height) and a door frame with its leaf
open into the room. Props stand with their back at z = 0 facing +z and carry their footprint ("size"), which
the assembler fits into rooms and uses as their collider (a waist-high box).

**Corridor layout:** a corridor `corridor` wide in front of the core's door, parallel to the front (no core:
through the middle of the plan). Each side of it, the floor along the corridor wall is split into rooms about
`roomWidth` wide (partitions snap to the front's bay lines, so they meet piers, not windows) running back to
the outer walls; ground shallower than `minDepth` stays open to the corridor; rooms deeper than `roomDepth`
are split into a row, each through a door from the one before. A room type is drawn by weight among those
whose `minWidth` and `minDepth` fit, types already on the floor count less, and the first whose main prop
(its first) finds room furnishes it. Props stand at anchors: back (the wall facing the door), front (the
door's wall), left, right or centre, at `along` (a share of the wall), slid to either end or the middle when
the door's way or another prop is in the way. On the ground floor the room in front of the entrance is an
open hall.

**Open layout:** no rooms. Items at "core" (one, `offset` from the core's door), "front" (backs to the
front wall) and "rows" (from behind a 1.8 m front strip back), swept along each line and placed where they
fit, at least `spacing` apart; a walkway out of the core's door and one from the entrance to the core stay
clear.

**By hand: the interior tool (2026-12-03):** select a Modular building and press I (or "Edit interior",
beside "Edit building"): one floor at a time (PageUp, PageDown, the palette's arrows) is drawn over the
building as an x-ray plan, partitions blue, doors green, props as their footprints with a tick at the front;
edited pieces orange, removed ones red (still there to pick back). Click a piece to select it and its room;
drag a prop to move it, R turns it a quarter, Delete removes the piece. The palette at the right: Remove,
"Kit's piece" (the edit goes), "Replace with" any prop of the floor's kit or the other floor kit (the
footprint centre and facing kept), the room's type ("Kit's draw", any type of the kit, "Empty"), and props
to place (the next click on the floor puts one there). Edits are the component's `roomTypes`,
`pieceEdits` and `addedProps` (one undo step each, saved with the scene and in the cells' .buildings
files; the inspector counts them and clears them all). A laid piece is known by floor, room and its number
in the room (`BuildingModulePlacement::piece`), so an edit holds while the building's other settings that
keep the rooms do; when the floor no longer lays that piece, the edit does nothing. A room's type by hand
lays that room anew (its piece edits go) and leaves the other rooms as the kit's draw laid them: the draw
still runs for that room. The roomTypes entries save the type as "kind" (an object's "type" key is an
element type in the XML scene file).

**Interiors by view (2026-12-03):** in a running scene a building's interior (floors, core, furnishing) is
built only while someone could look in: within `interiorDistance` (400 m) of the game camera and in a cone
round its view (the whole view at up to 21:9, plus 10 degrees), or within 40 m whatever the view, so turning
round finds it there. Past that, or out of view, the building is its shell behind the fake-interior glass.
Zoom never moves the distance: a narrower view only narrows the cone. That is the fair-visibility rule
(engine_notes.md): whether a player inside a window can be seen depends on distance only, the same through
binoculars as without, and 400 m is past where a person in a window is more than a few pixels at normal
zoom. Colliders: within `colliderDistance` (60 m). Closing waits 3 s out of view (straight away past 1.1x
the distance); at most 3 buildings change a frame, the nearest first (`BuildingAssembly::UpdateInteriors`,
from SceneFramePreparation). The editor always shows interiors; 0 for either distance: always built.
Measured: Times Square's 42-floor building 1022610 (Modular, 515k collider triangles) builds its colliders
from 40 m only, its furnishing at 250 m, and stays a fake-interior shell at 700 m.

**The city's buildings (land use, 2026-12-03):** `city_assembly.floor_kits` picks a record's floor kits from
its MapPLUTO building class (first letter), else its land use; a building stores them only where they differ
from its facade kit's own. Classes with stores (C7, D6, D7, O8, and walk-ups or elevator apartments on mixed
land use 4) get the shop on the ground floor; offices under 6 floors have no lobby.

| Class (land use) | Ground floor | Above |
|---|---|---|
| A, B houses; C walk-ups (1, 2) | Apartments | Apartments |
| D elevator apartments; H hotels (3) | Lobby | Apartments |
| S residence with stores (4) | Shop | Apartments |
| K stores | Shop | Shop |
| L lofts | Shop | Open office |
| O offices | Lobby | Offices |
| (5 commercial) | Shop | Offices |
| institutions, industry, transport, parking, open space | the facade kit's | |

Over the 45,033 records: 16,629 apartments throughout, 12,054 shops under apartments, 6,356 lobbies under
apartments, 2,536 stores, 1,756 office towers, 810 small office buildings, 592 shops under offices; 4,300
(institutions, industry, transport) keep their kit's, and stay boxes anyway.

## Default interiors (2026-12-07)

Every kit building now has a furnished interior by default: Modular, from the kit's floor kits. Hero buildings
get their own setup later.

**Kit inventory (what has a floor kit):**

| Kit (base `Assets/Buildings/Kits`, apocalypse `Assets/Apocalypse/Kits`) | Ground floor kit (base / apocalypse) | Upper floor kit (base / apocalypse) | Default interior |
|---|---|---|---|
| BrickTenement | Shop / Convenience | Apartments / Apartments | Modular |
| Brownstone | Apartments / Apartments | Apartments / Apartments | Modular |
| CastIronLoft | Shop / Clothing | OpenOffice / OpenOffice | Modular |
| GlassResidential (tower kit) | Lobby / Lobby | Apartments / Apartments | Modular |
| GlassTowerContemporary (tower kit) | **TowerLobby** (new; was Lobby) | **OfficeTower** (new; was Offices) | Modular |
| GlassTowerModernist (tower kit) | **TowerLobby** (new; was Lobby) | **OfficeTower** (new; was Offices) | Modular |
| Art deco tower, post-war brick, institutional, industrial (research table above) | no kit yet | | |
| Boxes: irregular footprints, institutions, industry, transport (about 34k of the 72k records) | no kit, no interior | | |
| Skyline towers over 60 m (4,255 boxes) | 3,864 assembled from the tower kits (2026-12-07); 391 stay boxes | | |
| Far stand-ins (assembled buildings' boxes past the loaded cells; far meshes past 150 m) | the far mesh is the building's shell with its floor slabs behind clear glass (levels 0-1; no furniture), the distant level's glass merged dark; the box has none | | |

Base and apocalypse kits share the floor kit names; the city's land use can still choose another
(`groundFloorKit`, `floorKit` per building; apocalypse shop kits such as Bank, Bar, Diner by
`apocalypse_interior_rule.py`).

**Where the default lives:** `kit.json` "interior" (0 None, 1 Floors, 2 Floors + core, 3 Modular), written by
`building_kit.py` and `apocalypse_kit_tenement.py` (`DEFAULT_INTERIOR`) and edited in the kit file like any kit
setting. `BuildingAssembly::interior` defaults to "Kit's default" (-1); `BuiltInterior()` resolves it. A
building that sets its own (inspector "Interior": None, Floors, Floors + core, Modular) keeps it, and it
round-trips through the scene and the cell `.buildings` files; the inspector's "Interior now" says what is
built and whether it came from the kit. Hero buildings: set the building's interior and floor kits (or edit
floors with the interior tool); `apocalypse_interior_rule.py --off` writes None into the archive records.
The tools now write `interior` only where it differs from the kit's (`building_archive.py` writes 0 for None,
nothing for the kit's default). The archives were not rewritten: the apocalypse records already say 3 (the
same as the default, so their far-mesh keys are unchanged); the base city's records say nothing and now build
Modular through the kit.

**New floor kits** (both settings; generated kit from `building_kit.py` FLOOR_KITS, apocalypse from
`apocalypse_interiors.py`, `--floor-kits` writes only the floor kits and pieces):

| Floor kit | Layout | What it lays |
|---|---|---|
| OfficeTower | open, with rooms | behind the core's line (left and right of it): meeting room, restrooms (stalls and sinks), office, pantry, copy room; in front: planters at the windows, rows of desk pairs and cubicles; a corridor along the rooms; elevators on the core |
| TowerLobby | open | reception at the core, elevators, benches along the front, rows of lounge seating and planters |

New floor kit items and layouts (engine): `"at": "coreWall"` places mirrored pairs on the core's front wall
at `offset` either side of its door (elevators); an open layout with `rooms` lays them as a row of rooms
along the back of the core's line (the corridor layout's room drawing), then the open items in front.
Elevator doors were added to Apartments, Offices, OpenOffice, Lobby (both settings) and Clinic.

New props: generated `cubicle` (1.7 x 1.7, desk, chair and panels), `elevator_doors` (1.3 m pair with frame,
indicator and jamb buttons), `toilet_stall`, `restroom_sinks` (Assets/Buildings/FloorKits/Props); apocalypse
`Pieces/elevator_doors.mesh` (flat architectural piece, generated like door_frame) and the groups
MeetingSet_Long (long table, 6 leather chairs) and LoungeSet (sofa, coffee table, 2 armchairs) from existing
modelled props. Open: apocalypse restrooms have toilets and vanities but no stall partitions; the pocket
behind the core stays empty.

**Performance design (tall towers):**
- Draws are shared prefab parts, so a tower adds instances, not draw calls: the 60-floor 40 x 30 m tower
  is 30 distinct meshes / 39 shared draws (generated kit), 38 meshes / 116 mesh-material draws (apocalypse),
  split into per-floor placement blocks (261 / 1,952) for culling.
- **Floor window** (new): furnishings are laid only on floors within `interiorDistance` of the camera (40 m
  near distance at least), measured from the footprint (sideways distance, then the vertical reach left), and
  interior colliders and interior doors only on floors within `colliderDistance` x 1.1. The built range is
  kept while it covers what is needed and is at most 2 x 2 floors larger (`FloorWindowMargin` 2), so walking a
  floor does not rebuild the building. Structure (floors, core, partitions) is still built whole; far bakes
  still bake every floor. `ENGINE_BUILDING_FLOOR_WINDOW=0` turns the window off for A/B runs. Inspector:
  "Furnishings now" shows both ranges.
- **Per-instance GPU cull:** streamed furnishing parts get `cullDistance` = `interiorDistance` x 1.1, so the
  GPU drops furnishings beyond the interior distance even inside a built building.
- Measured in the test process (dev PC, `TestTallTower`): the 60-floor tower is 14,625 placements (6,308
  props) generated, 15,814 (7,492 props, 21,199 instances) apocalypse, assembled on a worker in 9-14 ms.
  From the street 20 m in front of it, the window is floors 0-15 at the default distances (colliders: a few
  floors); from floor 30: floors 12-44. Interior collider triangles, every floor vs the street window:
  192,760 vs 56,072 (apocalypse), 118,808 vs 34,536 (generated).
- City: the densest 7 x 7 loaded window is 1,825 buildings, now all Modular: 656,109 placements (461,949
  inside, 136,508 props), assembled in about 220-345 ms of worker time in total (test process).
- Estimates for the target machine: a 60-floor tower close up costs about 30-120 shared draws extra (the
  meshes are shared with every other tower of the kit) and up to 20k GPU-culled instances; the CPU side is
  one block test per floor block (up to 1,952 per apocalypse tower), the likeliest lever if towers show up in
  profiles (merge a floor's blocks). A street view adds no draw calls per building beyond the city-wide
  shared parts, about 100-300k instances in range before GPU culling, and interior colliders for the 1-4
  nearest floors of buildings within 66 m.
- `interiorDistance` defaults to 1000 m in code (the text above says 400 m, the earlier design value):
  measure 400 m on the target machine and lower the default if street views are heavy.

**Caveats:** the base city's far-mesh keys change (the building's interior now serializes as -1), so the
`.local` far cache rebakes on first run, now with interiors. The apocalypse far meshes (tracked) keep their
keys; the tower ones show the old office furnishing until rebaked (barely visible at 150 m and beyond). Office
records pinned to "Offices" on the glass tower kits (about 50 per archive) keep the corridor Offices kit until
the city is rebuilt (the tools now map tower kits to OfficeTower and TowerLobby). The editor builds every
interior (as before), so the base city in the editor now shows furnished buildings.

## Fake interiors (2026-12-01)

Every vision pane is its own glass part (`<module>_glass.mesh`, beside the module on the kit's glass material),
drawn by `Assets/Shaders/BuildingInterior.hlsl` with the material's Interior properties (`interiorEnabled`,
room depth, lit share, light brightness, daylight, blur, blinds, furniture, transmission). Interior mapping:
the pane's uv square is a room (whole numbers pick it: a bay and a storey, two bays on the towers), its size
from the mesh, its depth from the material; a ray from the eye meets the back wall, side walls, floor,
ceiling or a furniture shape, blinds hang in the window. Rooms differ by a hash of the room and the object's
position. Daylight is the sky's brightness (not its blue) fading toward the back; lit rooms add ceiling
lights. The glass on top is the engine surface (reflection); only white vertex colour shows a room
(spandrels and the glass parapet are grey).

Materials: `glass_<glass>.material` is the dark/blurry preset (daytime city: 8 % lit, blurred, dim) and
`glass_<glass>_lit.material` the evening one, for bronze, silverblue, grey (towers) and window (masonry
kits); swap a building's glass parts to the other to change it. Presets live in `INTERIORS`
(`tools/building_kit.py`).

## Status

- 2026-12-01: research above; `tools/building_kit.py` generates the brick tenement, brownstone and cast-iron loft
  kits (vertex colours) and assembles sample buildings on the road test scene's "Kit row".

## Buildings: layers, LOD and kits (2026-11-30)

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

## Pieces, outlines and hollow shells (plan, 2026-12-02)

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
| Kit's default | what the kit's `interior` says: Modular for every kit since 2026-12-07 | every kit building unless set |
| None | the shell; windows keep the fake-interior glass (stage 7) | buildings set to it (hero setups, boxes) |
| Floors | slabs and ceilings at every floor line | buildings seen into or entered |
| Floors + core | and a stair/elevator core with a doorway per floor | enterable buildings |
| Modular | and each floor furnished from a floor kit: partitions, doors, corridors, room props by room type (shop and lobby on the ground floor, apartments or offices above, by land use; "Floor kits" above) | hero buildings, play spaces |

With an interior the glass turns clear (the real floors show); interiors are built where the camera can look
in (within 400 m, in view) and colliders within 60 m ("Interiors by view" above), the shell's inside faces cost little elsewhere (back faces culled from
outside), and the distance rings (stage 5) drop to outside faces, then merged shells.

