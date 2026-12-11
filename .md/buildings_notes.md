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

### Concrete and expressed-structure towers: references (2026-12-08)

Kits where the structure shows and the glass fills it, and concrete in place of brick (web research,
sources below):

- **Cast-in-place concrete grid (Kips Bay Towers, I. M. Pei, 1963; 2 x 21 floors):** apartment towers built
  in concrete when nearly every apartment tower of the time was brick. The facade is a uniform concrete grid:
  slim columns on every bay line, a deep slab band at every floor up to the sill, and windows set about 0.5 m
  back. Through-wall air conditioners sit at the window's foot, and the openings' inner edges are chamfered.
  From the photos: about 1.5 m bays, 2.75 m floors, a plain concrete band at the roof, and the base open
  between columns. Kit **ConcreteGridTower** (built).
- **Precast concrete fins (MetLife / Pan Am Building, 1963; 59 floors):** about 9,000 light-tan Mo-Sai
  precast panels from the 10th floor up, each 1.8 x 4.0 m (6 x 13.67 ft) around a 1.2 x 2.4 m (4 x 8 ft)
  window. Vertical concrete mullions project 330 mm (13 in) between the panels, with flat spandrels between
  floors. It was one of the city's first precast concrete exterior walls. Kit **PrecastFinTower** (built): 1.829 m bays,
  4.17 m floors, the window 0.12 m in, the fins tapering from 0.30 m to 0.10 m, a louvred top between them.
- **Steel diagrid (Hearst Tower, Foster, 2006; 46 floors):** a glass curtain wall behind an exposed steel
  diagrid. The nodes are on a 40 ft (12.2 m) module, four floors apart, and the triangles' glass panes are
  four storeys tall. It fits the kits' four-storey blocks (`floor.block4`). Kit **SteelDiagridTower** (built): a block four bays
  (6.1 m) wide, kit.json `blockBays` 4, one X of the diagrid corner to corner. Known difference: the Hearst's
  diagonals cross only at the nodes; with the same module in every block they also cross mid-block, so the
  diamonds are half the size (same 70 degree angle). Matching it needs blocks that alternate by row and
  column, which the assembler does not do yet. Short edges stretch or squeeze the 6.1 m block.
- **Concrete mid-rise in place of brick (Adam Clayton Powell Jr. State Office Building, Harlem, 1973):** broad
  light concrete piers with window strips set back between them (dark spandrel panels, bronze lights), the
  ground floor recessed behind the piers, a solid attic. Not board-formed, as first planned: the photos show
  smooth piers. For the post-war institutional and office buildings now drawn in brick. Kit
  **ConcreteFrameMidrise** (built): two-bay blocks (3.05 m, `blockBays` 2), 3.66 m floors, a 1.6 m deep
  arcade at the ground.
- **Glass:** curtain walls in the photos read as mirrors (sky and neighbours, the rooms behind barely
  visible). From 2026-12-08 every kit's glass is smooth and fully reflective, with little of the room showing:
  towers about a quarter (`interiorTransmission` 0.22), punched windows less than half (0.45).
- **Clear glass (over real interiors; 2026-12-08, user: glass towers read as stacks of bare floors):** two
  causes. (1) Near buildings drew no clear glass at all: their parts are shared instance blocks, which only the
  batched (GPU-culled) path draws, and the batcher kept every blended draw out of it, so the glass fell to the
  ordinary path with no placements (`SceneInstanceBatching.cpp`: blended instance-block meshes now batch; they
  stay out of the depth prepass). Shown by painting the clear glass red: far meshes turned red, near buildings
  did not. (2) The clear glass was 60 % opaque at half the kit glass's metallic; blended output scales its
  reflection by its opacity too. Now `building_kit.CLEAR_GLASS`: towers 90 % opaque with the kit glass's full
  metallic and deeper tints (bronze 0.24/0.15/0.07, silver-blue 0.22/0.35/0.46, grey 0.16/0.21/0.24), punched
  windows 72 %. The floors show faintly through. Far meshes read the material by path: no rebake.
- **Concrete darkened (2026-12-08, user: "darken the super light buildings/concrete"):** the eight
  Concrete034 kits (the glass towers, concrete grid, precast fins, diagrid, concrete frame, art deco) take
  their tone from the vertex colour (concrete 0.78, light precast 0.82, limestone 0.76: near white) over a
  texture normalised to mean 1. Their wall and trim sheet materials' `baseColor` is now
  `apocalypse_kits.CONCRETE_TINT` (`wallTint`, `trimTint`: 0.4, about 0.31; 0.6 still read near white, and
  the slab edges, columns and spandrels are trim). The far cards' Blender render takes both in (it read only
  the texture tints: `brickTint` x wall `baseColor`, `sheetScale`); cards and far meshes rebaked (far meshes
  bake the material colour). Near: slab bands and columns ~120 sRGB in sun (were 135-170).
- **Tenements and brownstones darkened (2026-12-08, user):** the tenement brick wall
  (`apocalypse_kit_tenement.WALL_COLOUR`) 0.86/0.84/0.78 -> 0.52/0.50/0.47, the brownstone plaster
  (`wallTint`) 1.0 -> 0.6. Their trim is unchanged. Cards re-rendered, far meshes rebaked. CastIronLoft (brick,
  0.95) is not changed.
- **Every lot assembled (2026-12-08, user: "assemble real buildings on those lots... all lots"):** about
  3,400 lots still drew their blockout boxes near (render mode 8, magenta). Causes and fixes in
  `tools/city_assembly.py`:
  - institutional/religious (2,776) and industrial/garage (887) styles had no kit (`KIT_FOR_STYLE` None).
    `STYLE_FALLBACK` gives them one by year: before 1945 institutional is brick with ground-floor windows
    (BrickTenement, `ground.window`), industrial the cast-iron loft; from 1945 both are ConcreteFrameMidrise.
    Over 120 m they are towers, as any style;
  - one-storey buildings under 7 m (1,707) stayed boxes: now down to `MIN_HEIGHT` 2.5 m, assembled as
    ground floor and crown (`floors_for` allows 1 floor below ground + one floor);
  - small and thin parts: `MIN_AREA` 50 -> 20 m², `MIN_SIDE` 4 -> 3 m (two bays).
  Result: 44,900 buildings assembled, 87 boxes left in "Buildings" (walls and slivers
  under 2.5 m or 3 m wide; `city_building_archive.py` prints the reasons). Walk bench (DX12, RTX 4090):
  median 14.9-15.7 ms, p95 25.9-26.2 ms, from 13.3 / 22.4 ms before: the added buildings cost about 2 ms.
- **p95 back under 22 ms (2026-12-08, user):** the old city data measured the same that evening
  (14.8 / 26.6 ms): most of the rise was other programs (a browser and Wallpaper Engine, ~3-4 cores),
  which the user kept running as the target condition. In spike frames every stage doubled at once
  (simulation-thread bound). Fixes:
  - shadow cache policy: `PrepareDirectionalShadowCascades` runs twice a frame and both counted
    frames, so every interval was half its stated length; an extra cascade was redrawn in 35-42 % of
    frames (each ~20 M triangles). Counted once a frame now, and two project shadow settings (Preferences,
    `RealtimeShadows` ContentRefreshFrames / FarRegionRefreshFrames, default 30; env
    ENGINE_SHADOW_CONTENT_FRAMES / ENGINE_SHADOW_REGION_FRAMES) bound the content-driven redraws;
  - `TerrainManager::FarStandInsReplaced` walked every child of a cell with GetComponent for each
    distant cell every frame (~4 % of the simulation thread): each cell's building list is cached;
  - the apocalypse scene's `BuildingFarMeshes.nearDistance` 150 -> 100 m (build_apocalypse_city
    FAR_NEAR_DISTANCE): a street view changed only in window detail on towers 100-150 m away.
  Walk bench (DX12, RTX 4090, background programs running): 11.9-12.3 ms median, p95 19.8-20.1 ms.
  Tried without effect: pipeline threads at above-normal / highest priority.
- **Ground pads (2026-12-08, user: floating stairs):** entrance steps stood in the air where the
  ground in front was uneven, and a footprint could not be cut flush into the surface-nets volume
  (outlines off the grid are rounded). `BuildingAssembly` "Ground" properties: `stampGround`,
  `groundBand` (ramp width, 2.5 m), `groundDrop` (pad depth below the ground floor; -1 = entranceDrop),
  `groundFill` (close the ground inside the footprint). `UpdateGroundStamps` (each frame, scene
  preparation) turns the ground-floor outline at the pad into a stitched stamp cut
  (`MakeTerrainStampCut`) and hands it to the terrain per cell
  (`TerrainManager::SetNearStitchCuts(..., NearCutSource::Buildings)`, beside the road curbs):
  near leaves cut their triangles exactly along the outline and ramp to the old ground over the band;
  `SyncCollisionCuts` gives the same cuts to the loaded cells' `VolumeTerrain` collision chunks
  (`SetExternalCuts`). Non-convex fills (L-shaped lots) are ear-clipped (`FillTerrainStampInteriors`).
  `tools/apocalypse_ground_rule.py` turns pads on where the entrance drop is at most MAX_STEPS
  (43,974 buildings); deeper drops (waterfront retaining walls) keep the ground as it is, a pad
  there would dig a pit. A/B only: ENGINE_BUILDING_GROUND_STAMPS=0. Seen: alleys beside raised
  buildings now lie flat at the pad, the base course shows, steps land on the ground, no holes.
  Cost: rehashing every building each frame was 0.47 ms; now a full pass only when the building list
  changes and a sixteenth of the buildings per frame otherwise (0.03 ms). What remains is the pads'
  terrain: +15 % terrain triangles (4.0 -> 4.6 M), GPU terrain +0.4 ms, recording +0.5 ms.
  The walk bench now runs at a running pace (PathCamera speed 12 -> 5 m/s, user; numbers not
  comparable with the earlier ones): pads off 11.06-11.10 / 14.7-15.0 ms, pads on 11.4-11.6 /
  15.3-16.1 ms median / p95 (DX12, RTX 4090, background programs running).
  Why (found the same day): `terrain_triangles` counts every terrain-format draw, and the
  distant building meshes are terrain-format. The pads were not adding ground triangles: each
  building's camera occluder box (BuildShadowProxy) started at the ground floor, and with the
  ground cut down to the street it left a slit up to the entrance drop under every box, through
  which the occlusion buffer saw the horizon; distant building meshes behind whole blocks stayed
  drawn (130 -> 378 a frame). The box now reaches down through the base course (foundation, else
  the kit's plinth depth). The pad's own fill is drawn no more either (`TerrainStampCut::
  fillCollisionOnly`: closed in the collision chunks, open in the near leaves, hidden by the floor).
  Walk bench with pads: 11.06 / 14.97 ms median / p95 (DX12, RTX 4090), as without them;
  terrain-format triangles 3.93 M (3.98 M without pads).
- **Seated buildings (2026-12-11, user: no concrete foundations; the terrain is stamped to the
  outline and the outline extruded down):** a building sinks to the lowest ground along its outline
  and the terrain meets its walls as it lies; on a slope, the ground rises against the uphill walls
  (user's choice over raising the terrain to the floor). New properties:
  `BuildingAssembly.baseCourse` (Building; off: no kit plinth, no basement storeys),
  `groundFollow` (Ground; the stamp is a flat cut, `TerrainStampCut::flat`: the ring takes the
  terrain's height, never under the ground floor, `flatFloor`) and `groundDepth` (Ground; the fill
  dug that far under the floor, `TerrainStampCut::pitDepth`: walls down from the ring and a floor
  in the collision chunks, clipped per chunk like the fill). With groundFollow the cut's height range
  reaches the building's top (the rising ground inside goes). Keep groundBand small (0.25 m):
  the strip takes the height of the terrain vertex across the band. Tests: MeshStampTests
  `SeatedPitCase`, BuildingAssemblyTests `TestBaseCourse`. Test scene:
  `Scenes/Apocalypse/building_ground_test.scene` (`tools/apocalypse_ground_test_scene.py`, its own
  hillside `Apocalypse/Terrain/GroundTest`; a seated row beside a raised row on the old rule).
  Captured 2026-12-11 (Vulkan): no gap or concrete where the ground meets the walls, no ground inside
  the footprints, stoops land on the ground; uphill, the ground covers the lowest windows.
  Applied to Manhattan the same day (.md/apocalypse_notes.md "Seated instead of raised").
  Plain wall where the ground covers a bay (2026-12-11, user): `BuildingAssembly.groundLine` (the
  ground along the ground-floor outline over the ground floor: x, z, height points in the building
  frame, linear between neighbours; serialized as flat triples, not in the generic inspector) and
  `groundBlind` (Ground, 0.8 m). The assembler (`GroundOverSpan`) takes the highest ground across
  each masonry bay's span on its wall (line segments within 0.5 m of the wall count; matched by
  position, so face numbering does not matter) and lays the kit's `floor.blind` stretched to the bay
  on every floor it covers by groundBlind or more: no window, door or glass there, and no fire escape
  on those floors. Glass kits keep their curtain wall (no plain module). `ground_line` in
  tools/apocalypse_ground_rule.py writes it (corners and at most 4 m apart; only where the ground
  rises 0.4 m over the floor somewhere). Test: BuildingAssemblyTests `TestBaseCourse` (4 m up the
  rear wall). Seen in building_ground_test: the frame tops of buried windows no longer poke out of
  the ground along uphill walls.

Sources: [Kips Bay Towers](https://www.wikiwand.com/en/articles/Kips_Bay_Towers),
[Kips Bay Towers (SAH Archipedia)](https://sah-archipedia.org/buildings/NY-01-061-0014),
[Adam Clayton Powell Jr. State Office Building](https://en.wikipedia.org/wiki/Adam_Clayton_Powell_Jr._State_Office_Building),
[MetLife Building](https://en.wikipedia.org/wiki/MetLife_Building),
[Hearst Tower (STRUCTURE magazine)](https://www.structuremag.org/wp-content/uploads/2014/09/F-Hearst-Tower-Feb-061.pdf),
[Hearst Tower (ENR)](https://enr.com/articles/13257-manhattan-high-rise-is-chock-full-of-jarring-juxtapositions),
[NYC brutalism (CityRealty)](https://www.cityrealty.com/nyc/market-insight/features/future-nyc/nyc-brutalism-the-good-bad-ugly/3003),
[Dezeen: NYC beyond glass facades](https://www.dezeen.com/2018/05/04/blue-glass-pleated-khaki-facades-new-york-stone-concrete-brick-skyscrapers/).
Reference photos (Wikimedia Commons): `.local/reference-images/kits/<Kit>/sources.md`.

### Art deco towers and the special towers (2026-12-08)

User request: give the 88 special towers (over 200 m, drawn as plain extruded footprints at every
distance; render mode 8 showed them untagged) real assembled buildings, with the kits they need.

- **Kit ArtDecoTower** (built), after 30 Rockefeller Plaza (1933) and the Empire State Building (1931):
  a coursed limestone pier 0.9 m wide on every bay line of a 2.5 m bay, the window strip 0.22 m behind
  it, a dark ribbed cast-aluminium spandrel from the floor to the sill and a short panel over the head,
  paired double-hung sashes on a stone sill, 3.81 m (12.5 ft) floors. Ground floor 6 m: the piers carried
  down, tall bronze shop windows on a granite plinth under a stone band; the entrance bronze doors under a
  cast grille in a stepped surround. Crown: the piers step in at their tops, the strip closed by a stone
  panel with three dark slots (30 Rock's setback parapets). Wall: Concrete034 tinted to limestone (no
  limestone set yet). References: `.local/reference-images/kits/ArtDecoTower`. Generated grid in
  `building_kit.art_deco_tower`, modules in `tools/blender/kit_glass.py` style "deco".
- **Setbacks:** art deco towers over 120 m (`city_assembly.SETBACK_HEIGHT`) get two upper tiers, the
  footprint stepped in 3 m at 55 % of the floors and 6 m at 80 % (`SETBACKS`; a step is skipped when the
  tier would be under 12 m across or 30 % of the footprint). Upper tier edges are all street fronts. 85 of
  925 art deco buildings got them.
- **Kit choice:** every "Art deco tower" record (15+ floors, 1920-1939) uses ArtDecoTower (was the
  cast-iron loft kit). A building over 120 m (`city_assembly.TALL`) whose style names no tower kit is a
  tower all the same: before 1945 ArtDecoTower (the Woolworth Building), after it PrecastFinTower for
  offices (land use 5), else ConcreteGridTower. City run: ArtDecoTower 925, PrecastFinTower 96,
  ConcreteGridTower 25.
- **Special towers:** `build_city_blockout.py` makes only landmarks up to `SPECIAL_HEIGHT` (200 m) special
  meshes now: the Flatiron Building and Grand Central (hero models later). The 88 towers were moved once
  (a migration with the script's own box rule): records got boxes and the skyline layer, their scene mesh
  objects and `Blockout/Special` meshes went, 155 boxes joined "Skyline buildings";
  `city_building_archive.py` then assembled them like every skyline tower (their boxes stand in, far
  meshes bake for them). Kits of the 88: GlassResidential 38, PrecastFinTower 14, GlassTowerContemporary
  14, GlassTowerModernist 11, ArtDecoTower 11.
- `SceneRenderMode::Buildings` (8) reads the category of the drawn object, not its runtime LOD level's
  mesh (`FillMeshDrawConfig`), and colours scene meshes under `/Blockout/` as blockout drawn near
  (magenta), so what is left as plain blockout shows.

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
   ground and at their first floor, edges coloured by kind (street orange, rear blue, party grey, alley purple), points
   and the middles of edges as handles. Drag a point to move it (cm-rounded); drag an edge's middle to add a
   point there; click an edge to select it and set its kind (street: the kit's full facade, rear: windows,
   party: blind, alley: windows, a service door, first claim on the fire escape) or a point to type its position; Delete removes the selected point (the two edges become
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

## Sides, alleys and back doors (2026-12-08)

Manhattan has few true alleys (the grid's blocks are built solid to the lot lines). What it has are gaps
between buildings, air shafts, service passages from a street to a rear yard, and rear yards themselves. A
building's sides follow from that.

- **Edge kinds:** `BuildingEdgeKind` (BuildingAssembler.h) has street 0, rear 1, party 2 and **alley 3**.
  An alley wall is a side or back wall facing another building across a gap it does not share: it is laid
  like a rear wall (plain windows), gets a service door, and takes the fire escape first. Set by hand in the
  outline mode (the "Alley" kind), or by the city import.
- **Spans:** an outline edge can hold several kinds along its length: a side wall that is party wall at the
  front and opens onto a gap at the back is two edges. `CleanBuildingOutline` keeps a straight-through point
  where the kinds on either side differ.
- **Detection (`tools/city_assembly.py` `edge_spans`):** each edge is sampled every 1 m (`SPAN_SAMPLE`) by a
  ray out of the wall. A hit on another building within 1.5 m (`PARTY_GAP`) is party wall. A hit 1.5-8 m out
  (`ALLEY_GAP`) whose ray does not cross a street is alley. Runs shorter than 3 m (`MIN_SPAN`) merge into
  the longer neighbour. The rest is street or rear by whether it faces a street.
  road_test box (130,-3200)-(360,-2600): 57 buildings, 21 alley edges on 15 buildings.
  Only assembled buildings count as neighbours: a box building in the blockout is not seen.
- **Service doors:** module role `ground.service` (`kit_tenement.py` `ground_service`: a steel door,
  frame, lintel, concrete steps up to the ground floor's raise, a caged lamp). It goes on one bay of every
  alley edge and of the first rear edge, and on a street side (not the front) of three bays or more half the
  time. It needs the kit to have the module (BrickTenement, Brownstone garden-level door, CastIronLoft in the
  Apocalypse kits; the generated city kits have none yet). The component setting `backDoors` (inspector,
  "Building") turns them off (0). Towers and upper tiers get none.
- **The interior decides the doors and windows:** `AssembleOutline` plans the inside before it lays the
  walls. It works out the floor plan and the stair core, and furnishes every floor; the walls are laid
  after.
  - **Door bay:** never one with the stair core behind it. On a corridor floor (Apartments, Offices), the
    bay where the corridor meets the wall: the door opens onto the corridor's end. On an open floor
    (shops, lobbies), the bay nearest the core's back. Among bays as good, the seed picks (without a
    furnished interior, any bay, as before).
  - **The way in:** the ground floor keeps the doorway and 1.2 m in from it clear (`FloorPlan::outsideWays`).
    Partitions leave a gap there and props keep out.
  - **Landing:** a door with a raised sill (kit.json door height: tenement 0.54 m, cast iron 0.9 m,
    brownstone garden door 0.15 m) gets a landing and steps inside, as the raised entrance does.
  - **Windows: partitions on piers.** Every window stays. Where a partition meets an outside wall with
    windows, it stands on a pier (within 0.15 of a bay from a bay line, `FloorPlan::pierReach`):
    - Front rooms' partitions snap to the front's bay lines, as before.
    - Back rooms' partitions snap to the back walls' own lines (`backGrid`), not the front's.
    - The walls between a deep room's row of rooms snap to the side walls' lines (`sideGrid`).
    - The corridor (`CorridorOf`) moves on from the core's front, or either way without a core, by up to
      a bay. It widens by up to 1 m, as little as puts both its walls on side-wall piers. The strip it
      leaves in front of the core stays open to the corridor; the back rooms beside the core are closed
      toward it.
    - Party walls have no lines: a partition meets them anywhere.
  - **Test:** the 12 side-alley tenements have 510 partition ends at windowed walls and none across a
    window. With the pier lines off, 204 are across one.
  - **Cost:** the city test's densest 7 x 7 window has 2.8 % fewer props (148,729 vs 152,982). Front
    rooms behind a moved corridor are shallower, and some fall under the kit's `minDepth`. Assembly time
    is unchanged within noise (about 550-625 ms either way).
  - **Unchanged:** buildings without a furnished interior assemble exactly as before when they have no
    service door (240 kit, outline and interior cases hashed before and after the door change).
  - **Test:** `TestServiceDoorsFromInterior`.
  - **Far meshes:** their cache key is the building's settings, not what the assembler lays. Bake with
    `--force` so far meshes match the new layouts.
- **Fire escapes:** the kit's `overlayRules` (tenement kit: chance 0.85, front 0.6). A building that is not
  given a front escape gets it on its first alley edge, else its first rear edge wide enough. NYC tenements
  carry most escapes on the street front (the 1901 law asked for front and rear), so front stays the more
  common.

### The setting's alleys (`tools/apocalypse_alleys.py`)

Dresses the gaps between the setting's standing buildings (from `world.buildings`; collapsed ones are
left out). It writes three object layers in the setting's `world.objects`, plus their settings in the
scene. It runs in `build_apocalypse_city.py` after the ruins and the buildings step.

- **Alley gates:** at each alley mouth (where an alley wall ends at its building's street edge), 0.45 m
  in. One of four, by seed:
  - left open (35 %);
  - an iron gate (20 %): two leaves and the top bar of Poly Haven `large_iron_gate`, stretched to gaps of
    2.2-4.6 m;
  - a chain-link fence with a gate (27 %);
  - a closed chain-link fence (18 %).

  Fences are Poly Haven `modular_chainlink_fence` panels at the count that stretches least, with posts
  between them. A gate leaf stands open 45 % of the time, swung 75-110° into the alley. The prefabs'
  colliders decide whether the way is blocked: a fence or a shut gate blocks it, an open leaf takes its
  collider aside. Gaps under 1.2 m are left alone. Mouths within 3 m of each other are one, because both
  walls of an alley find the same mouth.
- **Alley wires:** stations every 5-11 m along an alley. Each carries 1-3 lines across the gap, between
  3.8 m and 1 m below the lower wall's top. The wires are generated tubes (`AlleyWire_Sag*` in
  `Assets/Apocalypse/Street`, 1 cm thick, sagging 0.12, 0.3, 0.6 or 1.1 m) stretched to the gap; they
  have no collider. A station within 2.5 m of one strung from the alley's other wall is skipped.
- **Alley clutter:** dumpsters and wheeled bins from the street models, Poly Haven trash bags and power
  boxes, along the walls, 2 m clear of the mouths. Dumpsters and bins need 1 m and 0.8 m of clear passage
  beside them.
- Heights come from the setting's terrain (`apocalypse_ground_rule.heights()`), falling back to the
  building's base.
- road_test box test: 5 mouths, 27 wires, 52 clutter pieces.
- A rerun on the same buildings writes the same file.

The brownstone's areaway railing (part of its ground bays, 1.75 m out on the sidewalk) turns back to the
facade at both ends of a street front: kit role `ground.railingEnd` (`railing_end` in
`tools/blender/kit_brownstone.py`). The assembler puts it where the end bay is the plain ground bay;
the stoop's cheek wall closes the entrance bay's side, and shopfronts have no railing. Before this, each
run stopped loose on the sidewalk at corners and alley mouths (`TestRailingEnds`).

The service-door modules (`ground_service*`, all three kits) were exported on 2026-12-08 with their
UVs written into the vertex colours. That showed as magenta and green bands at every service door.
The cause: in Blender 4.5, adding the colour attribute moves the mesh's attribute storage, so the
UV-layer handle taken before it wrote into the colour layer. `make_object` and `load_mesh` in
`kit_tenement.py` now look both layers up by name after creating them. The modules have been rebuilt;
no other kit mesh was affected (checked: every module's colours lie in 0-1).

Known gaps:

- Courtyard walls do not close windows: only each tier's outline (its alley and rear walls) is checked.
- Hand edits on a Modular building (room types, piece edits) are keyed by room and piece number. Where
  the corridor moved or a row of rooms split differently, they may now point at another piece.
- The brownstone garden door sits below the parlour floor, as on the real houses, so the interior behind
  it is the floor plate's underside.
- Brownstone and cast-iron kits have no fire-escape module.
- Bay overrides on archive buildings are keyed by edge, so a re-import that splits an edge differently
  moves them.
- The areaway railing stands at the building's base height. Where the sidewalk falls away along a
  front, it hangs over the slope.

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

Building impostors (stand-ins past the far meshes, the review scene and its controls): see
[building_impostor_plan.md](building_impostor_plan.md) (2026-12-09).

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
  today), or adding it rebakes every cell. Kit files are not hashed: after changing a kit's meshes or levels,
  rebake the tracked cache with `BuildingFarMeshBake <world.buildings> --cache <dir> --force`.
- **Far cards (2026-12-08):** each kit's window, block and ground modules draw a card as their last level
  (past the kit's second `lodDistances`): one quad of the module rendered straight on in Blender (surface
  colour, alpha 0 through its glass and openings), all of a kit's in one masked atlas (`far_cards.material`).
  The clear glass and floors behind show through, and the ground floor keeps the building's own module
  layout. kit.json `lodMaterials` gives a level mesh its own material; colliders skip those levels. A module
  whose trim stands more than 0.5 m proud (stoops, canopies) keeps that trim as geometry; a tower module
  that is all trim and proud gets no card. Made by the `farcards` step (`tools/apocalypse_kit_tenement.py`
  for the tenement, `tools/apocalypse_kits.py <Kit>` for the rest). A flat textured shell per building
  was tried first and dropped: one tiled facade cannot follow each building's module layout.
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

