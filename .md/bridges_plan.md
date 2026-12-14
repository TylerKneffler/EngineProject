# Bridges and tunnels: plan (abandoned city, 2026-12-10; revised the same day)

Bridges joining Manhattan to the outskirts (`tools/apocalypse_outskirts.py`: forest, plains and the real
main roads across the rivers), the outskirts' own river crossings, and the four river tunnels. Decks exist
(phases below); the crossings are not built yet: every road stops at the shore, and `apocalypse_outskirts.py` leaves out OpenStreetMap bridge ways over water
(they are this plan's). Open items are in `todo.md` ("Bridges").

## The crossings

From the OpenStreetMap cache (`.local/apocalypse/outskirts/osm_roads.json`, motorway to secondary; bridge
ways summed by name, metres over water from the setting's heights). Positions are city-frame x, z (m).
Deck heights are approximate, from memory: check each against a source before building it.

**Manhattan to the outskirts** (phase 4 builds these first):

| Crossing | River | Kind | Over water | Lanes (OSM) | At (x, z) | Deck over water (approx.) |
|---|---|---|---|---|---|---|
| George Washington Bridge (two levels) | Hudson | suspension, steel lattice towers | ~1,070 m | 4 + 4 upper, 3 + 3 lower | (-1,950, 7,480) | ~65 m |
| Alexander Hamilton Bridge (I-95) | Harlem | steel arch | ~250 m | 4-5 | (-170, 7,780) | ~30 m |
| Washington Bridge | Harlem | twin steel arches | ~85 m | 2-3 | (-50, 7,930) | ~40 m |
| University Heights Bridge | Harlem | swing truss | ~120 m | 4 | (-110, 10,010) | low (~8 m) |
| Broadway Bridge | Harlem / Spuyten Duyvil | lift span | ~230 m | 2 | (-400, 11,210) | low |
| Macombs Dam Bridge | Harlem | swing truss | ~160 m | 2-4 | (340, 5,900) | low |
| 145th Street Bridge | Harlem | swing truss | ~180 m | 4 | (860, 5,080) | low |
| Madison Avenue Bridge | Harlem | swing truss | ~230 m | 2 | (1,110, 4,530) | low |
| Third Avenue Bridge | Harlem | swing truss | ~150 m | 3-5 | (1,560, 3,960) | low |
| Willis Avenue Bridge | Harlem | swing truss | ~185 m | 2-4 | (2,080, 3,810) | low |
| Robert F. Kennedy Bridge (three spans via Randall's/Wards Island) | Harlem, Hell Gate, Bronx Kill | suspension + lift + truss viaducts | ~1,130 m | 2-5 | (3,020, 2,640) | ~40 m (Queens span) |
| Queensboro Bridge (over Roosevelt Island) | East River | cantilever truss, two levels | ~1,580 m | 2-3 per roadway | (2,610, -1,860) | ~40 m |
| Roosevelt Island Bridge | East River (east channel) | lift span | ~190 m | 2 | (2,860, -880) | low |
| Williamsburg Bridge | East River | suspension, steel towers | ~1,800 m | 2 + 2 | (3,630, -6,770) | ~40 m |
| Manhattan Bridge | East River | suspension, two decks | ~1,660 m | 1-3 per roadway | (2,580, -8,100) | ~40 m |
| Brooklyn Bridge | East River | suspension, stone towers | ~840 m | 3 + 3 | (2,490, -8,580) | ~40 m |

Not bridges: the Lincoln and Holland Tunnels (Hudson) and the Queens-Midtown and Brooklyn-Battery Tunnels
(East River). Open through the volume terrain: "Tunnels" below.

**Outskirts to outskirts** (phase 5): the outer roads stop at these today. Throgs Neck (~5.2 km of bridge
ways), Bronx-Whitestone, the New Jersey Turnpike's Hackensack and Passaic crossings (Eastern and Western
Spurs), the Pulaski Skyway, the Lincoln Highway Hackensack and Passaic bridges, New Wittpenn, Pulaski
Bridge and Greenpoint Avenue (Newtown Creek), Hamilton Avenue and the Gowanus Expressway viaduct, and the
small Bronx River and Hackensack bridges.

## What the engine lacks

Roads are terrain trails: each road is carved into the ground and shaded by the terrain shader (markings,
wear and paint come from the trail network's road records). A bridge needs a road that leaves the ground.

1. **Deck spans on a Road.** Add stretches (metres along the path, as RoadKit sections) where the road
   keeps its points' own heights. There it is neither carved nor painted into the terrain, and ground
   cover and the placement rules stop keeping off it. The trail network must also stop counting it as a
   crossing at grade, or a deck over another road makes a junction. Junctions at a deck's ends stay as
   they are. Set in the inspector; edited with the road tool (drag a point up).
2. **Deck surface.** A generated deck mesh (roadbed slab, parapets, the expansion joints) per span, in
   road space (u along, v across). Its material draws the road's markings and wear. This means moving
   `TerrainTrailRoadPaint` (Object.hlsl) behind a function that takes the road record and road-space
   coordinates, rather than a terrain position (a shader refactor: `/shader-check` before and after).
   Colliders on the deck.
3. **Approaches.** Embankments and viaduct ramps where the road climbs from the ground to the deck. An
   embankment is a carve with a raised profile (the terrain fill under the road), a viaduct a deck span
   on piers. The Manhattan, Williamsburg and Queensboro approaches run 300-600 m inland on each side.
4. **Kit on decks.** RoadKit samples the terrain for its heights (`heightAt`). On a span it must take the
   deck's height, so abandoned traffic, wrecks and scenes stand on the bridge, which is the iconic view.
   Junction fills at the bridge ends work as they are.
5. **Structure.** Towers, cables, trusses, arches and piers, from a bridge kit chosen per span:
   - parametric generators for what is truly parametric: girder spans, truss panels, pier columns, deck
     segments, suspender and main-cable curves (a catenary between the towers' saddles);
   - landmark towers modelled in Blender to real references (`.claude/rules/modelling-assets.md`): the
     GWB's steel lattice towers, Brooklyn's stone Gothic arches, the Manhattan and Williamsburg steel
     towers, the Queensboro cantilever piers, the Hell Gate (RFK) towers. Look for licensed scans or
     models first; this is a large modelling job, one bridge at a time with your go-ahead.
6. **Far view.** The GWB and the East River bridges are visible from anywhere along the rivers (2-10 km).
   Each needs a far level: a baked far mesh or impostor, as the buildings have (`BuildingFarMeshes`).
7. **Setting state.** Per bridge: intact; damaged (holes in the deck, a sagging span); collapsed (a span
   gone, its ends barricaded); or blocked (a roadblock scene, a jam of wrecks: kit scenes already exist).
   These are ordinary properties of the bridge object, so the editor can change them. Which bridges stay
   passable is a gameplay decision for you.

## Decisions (user, 2026-12-10)

- **The crossings join the island to the outskirts over the water**: the real bridges in the table above, from
  the city's streets to the outer main roads (`tools/apocalypse_outskirts.py`), not test humps.
- **Flat decks.** A real deck is level or on a gentle grade (2-5 %), at its real height over the water, and
  reaches the ground through long approaches (viaducts on piers, or embankments), not a hump from shore to
  shore. The deck's profile comes from the points' heights (as now), set from sources per bridge.
- **Piers and towers are hand-placed objects**: each pier, tower and anchorage is an ordinary scene object (a
  prefab with its mesh and collider) a person can move, add or delete in the editor; a tool may place the
  first set at the real positions, the result is still those objects. The deck rests on them visually; the
  deck itself stays the road's (`RoadDecks`).
- **Real New York bridge types and styles**, one kit per type, landmark parts modelled to references:

| Type | Bridges | What it needs |
|---|---|---|
| Suspension, stone towers | Brooklyn | Gothic double-arch granite towers, main cables, diagonal stays, the raised promenade between the roadways |
| Suspension, steel towers | Manhattan, Williamsburg, George Washington | steel towers (Manhattan's arched portals, Williamsburg's lattice, the GWB's open lattice), cables, suspenders, stiffening trusses (Manhattan, Williamsburg), anchorages |
| Cantilever truss | Queensboro | steel cantilever trusses with finials on masonry piers, upper and lower roadways, the Roosevelt Island pier |
| Suspension + lift + truss | Robert F. Kennedy (Triborough) | the Hell Gate suspension span, the Harlem River lift span with its towers, the Bronx Kill truss, long viaducts |
| Steel arch | Washington Bridge, Alexander Hamilton | arch ribs under the deck, spandrel columns, masonry approach arches (Washington) |
| Swing truss | Macombs Dam, 145th Street, Madison Avenue, Third Avenue, Willis Avenue, University Heights | a through truss on a centre pivot pier with a fender, low over the water |
| Vertical lift | Broadway, Roosevelt Island | lift span between two towers |
| Girder viaduct | approaches, outskirts crossings | parametric girders on parametric piers (generated: truly parametric) |

- **Sources for dimensions and looks** (user, 2026-12-11): before modelling a bridge, take its dimensions from
  measured or original drawings where they exist, photos for the look. Checked 2026-12-11 on Wikimedia Commons
  (which mirrors the Library of Congress HABS/HAER sets; loc.gov refuses scripted requests):
  - HAER measured drawings: only Brooklyn (NY-18, one sheet: plan, elevation, Manhattan tower detail with
    dimensions). None found for Queensboro (NY-19), Manhattan (NY-127), George Washington, Williamsburg,
    Triborough or the Harlem bridges.
  - Copies of original drawings: Macombs Dam (HAER NY,31-NEYO,175: bridge elevation, lattice girders, piers).
  - HAER photo sets (public domain, many detail views): Brooklyn ~100, George Washington ~90, Macombs Dam ~73,
    University Heights ~30, Triborough ~27, Manhattan ~14, Queensboro ~12.
  - Original design drawings for the East River bridges are at the NYC Municipal Archives ("Brooklyn Bridge
    drawings and plans"; "New York City bridge plans and work records circa 1895 to 1970"); not online.
  - Otherwise: published dimensions (Wikipedia and its sources, engineering histories) and photos, stated as such.
  References go in `.local/reference-images/bridges/<bridge>/` with `sources.md`.
- **Tunnels** (Lincoln, Holland, Queens-Midtown, Brooklyn-Battery): open, through the volume terrain; see below.

### Brooklyn Bridge dimensions (HAER NY-18 sheet, 1985; Wikipedia, 2026-12-11)

Main span 1,595 ft 6 in (486.3 m); land (side) spans 930 ft (283.5 m) each; anchorages 129 ft (39.3 m) long;
approaches 1,562 ft 6 in (Manhattan, 476.3 m) and 971 ft (Brooklyn, 296 m). Bridge floor 85 ft (25.9 m) wide.
Mid-span clearance 135 ft (41.1 m) over mean high water (Wikipedia: 127 ft navigational); 110 ft (33.5 m) at
the towers. Towers 276 ft 6 in (84.3 m) over the waterline, 140 ft (42.7 m) across the bridge by 59 ft (18 m)
along it at the waterline; two pointed roadway arches 33 ft 9 in (10.3 m) wide, 117 ft (35.7 m) to the vault,
the pointed head 36 ft high on a 46 ft radius. Four main cables 15.75 in (0.40 m), two outside the roadways and
two in the median, over cast-iron saddles in the tower tops; suspenders every ~7.5 ft (from memory: check);
about 400 diagonal stays fanning from the tower tops; stiffening trusses 33 ft (10 m) deep; the promenade 18 ft
(5.5 m) over the roadways. Maintenance: two handropes over each main cable on stanchions (HAER photo NY-18-38).
- **Maintenance access, as objects and meshes only** (user, 2026-12-11): each type's kit includes the access
  parts real bridges carry; they have walkable colliders, but no climbing mechanic is planned. Built with the type,
  generated where parametric (handropes, stanchions, ladders, grating, rails). From memory, check each against
  references before building:
  - suspension: handropes about 1 m above each main cable on stanchions every few metres, deck to tower
    top (GWB cables ~0.9 m thick, Brooklyn ~0.4 m); ladders or stairs inside steel towers with hatches
    to the top, exterior ladder runs on Brooklyn's stone towers; saddle platforms on the tower tops;
    doors and stairs into the anchorages' cable chambers;
  - under the deck: grated catwalks along the stiffening trusses and the inspection travellers on their rails;
  - deck level: service walkways at the edges, access doors in the parapets, ladders down to pier tops;
  - trusses and movable spans: catwalks through the truss, ladders to the swing bridges' control houses and
    up the lift bridges' towers.

### The crossings laid (2026-12-11, `tools/apocalypse_bridges.py`)

**Shore to shore** (user, 2026-12-11): each bridge ends at the water's edge (15 m onto the land, short of any
building) and does not run long approaches into the city; the real approach viaducts are left out. Where the bank rises to the deck's design height within 200 m of the water (a gorge: the Washington and Alexander Hamilton bridges' bluffs), the bridge runs on to its top, where the real deck lands; the GWB reaches 450 m, to the Palisades' top and to the Manhattan bank's top before the buildings. Joints never run over ground steeper than 60 % over 10 m (a terrace edge: 145th Street's Manhattan end first dropped 6 m in 5 m onto the Harlem River Drive). The deck leaves
each shore at the ground and climbs at 8 % at most towards its design height, so most decks peak lower than the
real ones (Brooklyn 27 m, Manhattan and Williamsburg 28 m, the Hell Gate span 19 m). The structure is fitted
between the shore ends: suspension anchorages at the ends with the towers inside (the real main span where it
leaves 50 m to each anchorage), cantilever and arch spans scaled down together where they do not fit; spans are
pitched up the deck; the Brooklyn tower is set with its roadway arches at the deck (sunk below the water where the
deck runs lower).

Eighteen water sections, each a group under "Bridges" in `manhattan_apocalypse.scene`: a profile Road along the OSM
centre line (a smooth quadratic offset off the water's principal axis: binned medians zigzagged between twin
carriageways); ends joined to the network by the tunnels' joint, else the shortest way along the OSM roads, else a
merging curve, none crossing a building's footprint nor passing back within a road's width + 8 m of its own bridge past 40 m from the end (all 36 ends join; Williamsburg's Brooklyn end runs about 700 m along the OSM streets to Borinquen Place, the nearest outskirts road); towers, trusses, cables (real sags where
known, a cable's low point 6 m over the deck at least), anchorage blocks with cable housings, River piers where the
deck stands 5 m up outside the spans; `RoadDecks` on the terrain. Ends run flush into the ground: the profile
starts on the ground under the road's middle (what `Road` classifies against; the highest ground across the road
only from 20 m in), `deckAbove` 0.3 so a deck starts nearly at grade (it was 1.5: a 1.5 m step and an open slab
end), and an approach fill (solid blocks, tops 0.55 m under the road, down into the lowest ground across it) under
the deck from each shore end until it stands 5 m up, where the piers take over. Anchorages are the same kind of
block under the deck, wholly inside the shore end (40 m), with low cable housings (2 m over the deck) beside the
lanes or inside the median, never on them: they first stood 8 m wider than the road, 10 m past its end, with
housings 5 m tall running 24 m onto the approach, walls at every suspension bridge's entrance. Ends too far
apart in height for 8 % (the Washington Bridge: a 47 m bluff to a 2.7 m bank over 300 m) take the gentlest grade
joining them (17 % there) instead of meeting halfway with an 11 m cliff at the low end. Joints bridge a dip (ground
higher on both sides, at most 150 m: University Heights' Bronx joint dived 7 m into the expressway cutting) at 8 %
from its rims, as a short overpass with fill under its ends. The decks' parapets rise over their first and last
10 m (`RoadDecks.parapetLead`), so a deck starting at grade has no wall at its entrance.

Joint grading (`--grade`, a one-off authoring step baked into `world.heights`; the heights before it are kept in
`.local/bridges/world.heights.before` and every rerun grades afresh from them): the ground under each road's
on-grade stretches is cut and filled to at most 8 % between the points that keep their heights (deck ends 2 m or
more up; the junctions with streets move at most 1.5 m), with 2:1 side slopes out to the ground (20 m at most),
nothing within 4 m of a building; placed objects move with it. The roads are then laid again on the graded ground
along the same routes. 3,294 vertices, cut 4.8 m and fill 4.0 m at most; 666 placements moved. Steepest on-grade
stretch per road before / after: 145th Street's Manhattan end climbed an 8 m ridge at about 75 %, now 13 %
(on the 4 m height grid); University Heights 69 → 22 % and Third Avenue 74 → 27 % (both short of room between an
overpass or deck end and the junction); Madison Avenue 65 → 11 %, Manhattan Bridge 71 → 13 %, the rest 8-13 %;
the Washington Bridge's 18 % is its own descent from the bluff. The Queensboro crosses Roosevelt Island over a
building with about 7 m to spare (as the real one). Outskirts forest and undergrowth were cleared from the archive
along the roads where they run under 25 m over the ground (one-off; a rerun clears nothing new).

Approximate, from memory (check against sources before refining each): every deck height but Brooklyn's, the spans
and tower heights of the steel bridges, their main-cable sags (Manhattan 45 m, Williamsburg 54, GWB 99.7, RFK 42),
the swing and lift spans' lengths. The steel towers are the generic `BridgeTower` styles, not the landmarks' own
shapes; only Brooklyn's tower is modelled (Blender, `tools/blender/bridge_tower_brooklyn.py`, granite = ambientCG
Bricks008 tinted buff). The RFK legs are separate roads; no Randalls Island hub joins them. Macombs Dam's Bronx end
joins the Major Deegan service road: Jerome Avenue and E 161st Street, where the real bridge lands, are not among
the outskirts' roads.

## Tunnels

The volume terrain can be bored (`TerrainVolumeEdit`: capsules and boxes subtracted along a path, or a mesh),
so a tunnel is the road running through a bore, as you described. One thing does not work as hoped: the road
paint and carve find their road by x and z only (`ObjectTerrainMacro.hlsli` `TerrainTrailSample`), so a
road painted on the bore's floor would also paint the ground above the tunnel. A tunnel stretch therefore
leaves the ground network the way a deck does, and its road is drawn by a liner instead:

1. **Tunnel stretches on a Road** (`Road.tunnels`, as `decks`): the trail keeps its points' heights there
   (below ground) and leaves the network (no paint or carve on the ground above).
2. **The bore** (done: `RoadTunnels` "Bore tunnels"; the real tubes are round cast-iron rings with a flat
   roadway and ceiling inside, so the bore is round past box sections at the entrances): volume edits subtracted along the stretch, saved with the terrain
   as authored edits (the terrain rule: a one-off authoring step baked into its data); entrances where the road
   meets the ground, cut into the slope as at the real ones (Lincoln's helix in Weehawken, Holland's plazas).
3. **The liner** (`RoadTunnels` beside `RoadDecks`, the same sweep): roadbed, the raised catwalk along one
   wall (the real tunnels' walkway: the escape path), tiled walls (glazed cream tile, the real tubes' look),
   the ceiling, an entrance facade at each end; colliders. It covers the bore's rough surface, so the volume only
   has to make room.
   Approaches (done): a Road's `tunnelRoofs` marks the roofed part of a tunnel stretch; the rest is an open
   trench (retaining walls rising from a parapet at grade to the entrance frame), so the road leaves grade
   inside the liner, with no step to the painted ground road.
4. **Fixtures as kit rows** (RoadKit on the tunnel stretch): the continuous light strip along the wall's top,
   exit signs, fire cabinets and emergency phones every ~100 m, cross-passage doors to the neighbouring tube,
   ventilation louvres in the ceiling. Abandoned traffic and wrecks as on any road (a jammed tube is the
   setting's best tunnel view).
5. **The escape path**: the catwalk, cross passages between tubes (Lincoln has three, Queens-Midtown and
   Brooklyn-Battery two), and stairs up inside the ventilation buildings (real ones: Holland's four, on both
   shores and two in the river) to the street: the walking route when the roadway is blocked or flooded.
6. **Setting state**: dark (no power), partly flooded toward the low point under the river (a water plane in
   the tube), or blocked at an entrance; properties of the tunnel object.
   Flooding is done: `Road.tunnelFlood` (metres over the lowest roadbed point), drawn by `RoadTunnels` with
   `waterMaterial` (`tunnel_water.material`, shader `CoveredWater.hlsl`).

**Water cut to the shore** (user, 2026-12-10; needed before any tunnel): the water today is one 40 km
blended plane at y = 0 ("Harbor water"), so it runs through anything below the waterline under land (a
tunnel approach, a basement, a station). A `WaterBody` component replaces it: water only where the
terrain's top surface (`TerrainField` seed heights) lies below the water level, cut along the shoreline
(marching squares on each cell's height grid), open water past the terrain's edge; rebuilt when the heights
change, so sculpting a shore moves the water (the whole map for now, about 1.1 s on a worker). Done
2026-12-10. Under the rivers the tunnels run below the bed,
so the water stays above them.

Markings on decks and in tunnels are the same work: the road paint as a function of road space
(`TerrainRoadPaint` with a road record, not a terrain position), drawn by the liner's and the deck's material.

### Profile roads (decided 2026-12-10, replaces authored tunnel stretches and the bore)

The first city tunnels (authored `tunnels`/`tunnelRoofs` stretches from `tools/apocalypse_tunnels.py`, a
volume bore, then patches for trenches, streets and objects) kept failing at the seams: the bore's soft
boxes and the near terrain leaves (2 m samples at best) left sandy ramps over the roadbeds, the box
sections opened holes in the streets above shallow roofs, streets and objects stood over open trenches,
and the roofs ran so shallow that the ground passed through the tubes. User decision: tunnels become
part of the road system. A road only has a height profile; the system works the rest out from the
terrain, live, so moving a point in the editor reshapes the cut, moves the portal and re-cuts the ground.

1. **Classification.** A Road with `profile` on runs at its points' heights. At publish it samples its
   path against the terrain's seed ground (across its whole width) and splits it: at grade (carved and
   painted as any road), open cut (the road `cutBelow` or more under the ground: walls, the ground cut),
   covered (`roofCover` or more of ground over it all across: the liner, nothing done to the ground),
   on a deck (`deckAbove` or more over the ground). These fill the trail's decks, tunnels and roofs; the
   authored strings stay for roads without `profile`. Portals and headwalls stand where cover begins.
2. **The ground follows the road.** RoadTunnels cuts each open part's ground exactly along the retaining
   walls' outer faces (stitched cuts on the near terrain leaves and the collision chunks); the walls'
   tops follow the ground beside them; a headwall over each portal reaches the ground. No volume bore
   (terrain is drawn only where its surface is: a liner through solid ground shows only the liner). The
   bore stays as an inspector action for rock tunnels.
3. **Crossing roads.** A road over another's open cut gets a derived deck there when the cut leaves
   headroom under it, else it ends at the walls with a barricade; derived by the network, not saved.
4. **Nothing stands in a cut.** Kit items and placed objects (and their distant stand-ins) inside a
   cut's ground are not drawn; moving the road brings them back. Nothing is deleted.
5. **Tools.** `tools/apocalypse_tunnels.py` only sets the tubes' point heights (steeper approaches, up to
   10 %) and turns `profile` on.

Order: 1-2 (test scene tunnel), 4, 3, then the city tubes. Steps 1-5 are in (2026-12-10, todo.md "Phase 4");
open: detail stamps (finer terrain near the camera where roads, portals and walkways ask for it: cells with a
stamp drawing their own detail chunks instead of the quadtree's 2 m leaves), and the Brooklyn-Battery Manhattan
portal under its ventilation building.

Hand-authored and baked (2026-12-10). The city's tubes are now hand-edited, not regenerated
(`tools/apocalypse_tunnels.py` refuses without `--regenerate`). The edits were made with `.local/tunnels/author.py`:
- Queens-Midtown tube 2 re-routed into Borden Avenue;
- Brooklyn-Battery Manhattan ends ramped at 15 % (portals 40 m from the ends);
- Lincoln New Jersey tubes 1 and 3 moved to the foot of the terrace step, so they enter its face instead of
  climbing it, with the approach roads' ends moved with them;
- duplicate control points removed (every tube had each point two or three times).

Then the profile was baked: each tube's classified stretches were written into `Road.tunnels` and
`Road.tunnelRoofs` and `profileHeights` turned off. `tools/bake_profile_roads.py` does the bake from one load
with `ENGINE_PROFILE_BAKE=<file>`. To reshape a tube later, turn `profileHeights` back on, move points, and bake
again. `tunnelRoofs` semantics: empty means roofed all through; otherwise the spans are the only roofed parts;
`none` means open cut all through. One spurious 6 m end deck on Lincoln tube 2 was dropped in the bake.

Portals at a bank's foot (Lincoln New Jersey, 2026-12-10) needed three engine fixes in `RoadTunnels`:
- headwalls are level at the lowest ground along the portal face (they stood as slabs over sloped banks);
- short open parts still cut their ground;
- an open cut's ground border crosses the road at road height at its open end (the border followed the
  wall tops, so the ground rose across the road into a step).

A portal must sit where the ground covers the frame (about 7 m over the road), with an open cut in front.
Putting it at the very foot leaves the bank's slope crossing the mouth. A cut-only "skirt" inside the tube
was tried and failed: the stitched border makes a terrain curtain. The roofed liner now has an outer shell,
so a tube whose ground dips below its top shows as a closed box.

Captures: `GameBackendCapture --shots <file>` visits many poses in one load. `.local/tunnels/make_shots.py`
writes angled entrance views for every tube end; it lifts the camera when buildings block the view.

Lessons from the first attempt (for anything else that changes the ground):
- Near the camera the ground is drawn by the distant quadtree's near leaves (2 m samples at best, coarser where
  their error estimate allows) and the cells' own volume chunks only collide; a volume edit's detail (1 m) is
  not honoured there, and its soft edge loses about a metre: volume boxes make sandy ramps, not cuts. Exact
  ground changes go through stitched cuts (`TerrainManager::SetNearStitchCuts`).
- `TerrainManager::GetTerrainField()` flushes pending trail carving (reloading carved cells): never call it per
  publish or per frame; `PeekTerrainField()` reads the field as it stands.
- Nothing that republishes roads may follow the field's revision: it changes as every cell streams in, and a
  republish rebuilds the whole network (kits, curbs, liners) and the cuts' terrain.

## Phases

Done (2026-12-10): deck stretches on a Road, `RoadDecks`, the kit standing on decks, phase 1 (the flat test
"Overpass" in `apocalypse_test.scene`), the pier kit of phase 2 (`BridgePier`; the placing step is open) and
the water cut to the shore, the markings on decks (`Material::roadMarkings`), and of phase 4 the tunnel
stretches, the `RoadTunnels` liner and a test tunnel through a ridge in `apocalypse_test.scene` (`todo_history.md`
"Bridges", "Tunnels"). The bore step and the four river tunnels in `manhattan_apocalypse.scene` are done too. Open in phase 4:
fixtures, cross passages and stairs, setting state, joining the entrances to the streets.

1. **Flat decks and approaches**: the test overpass rebuilt as a real overpass (level deck over the street,
   3-5 % ramps, girders); kit vehicles pitched to the grade.
2. **Piers as objects**: a pier kit (column, hammerhead or two-column bent, masonry pier with cutwater for
   water piers; parametric) and a tool step that places them along a deck at a spacing, as ordinary objects
   to move by hand; the deck's underside girders between them.
3. **Markings on decks and in tunnels** (shader refactor, `/shader-check` before and after).
4. **Water cut to the shore** (`WaterBody`, above), then **tunnels**: tunnel stretches, the bore, the liner, fixtures, the escape path; first a test tunnel through
   a hill in `apocalypse_test.scene`, then the four Manhattan tunnels from OSM (`tunnel=yes` ways; the
   outskirts script drops them today).
5. **Manhattan's bridges, one type at a time**: the road joined to the city's streets and the outskirts roads
   at the real landings, deck heights from sources, piers placed, then the type's structure (generated where
   parametric, landmark towers modelled in Blender to references: Brooklyn first, with your go-ahead on each).
6. **The outskirts' crossings** (girders and trusses), far views (baked far meshes), setting state (collapsed
   spans, roadblocks), a perf pass (state the GPU with every number).

## Open questions for you

- Tunnels: decided 2026-12-10 ("whatever works best/matches the rest of the roads"): the liner approach.
- Which crossings stay passable in the setting (all intact; a few collapsed; one way out only)?
- Do the outer roads join the bridges at the real interchanges (OSM's link ramps near the landings), or at
  simple at-grade junctions?
