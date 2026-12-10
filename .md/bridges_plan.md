# Bridges: plan (abandoned city, 2026-12-10)

Bridges joining Manhattan to the outskirts (`tools/apocalypse_outskirts.py`: forest, plains and the real
main roads across the rivers), and the outskirts' own river crossings. Nothing is built yet: today every
road stops at the shore, and `apocalypse_outskirts.py` leaves out OpenStreetMap bridge ways over water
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
(East River). Their approaches end at portals; a later item can open (or flood) them.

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

## Phases

1. **Deck spans** (engine): Road deck stretches (no carve, no paint, no grade crossing), the deck mesh and
   its collider, markings through the refactored road paint. Check on a test scene: a straight road over a
   200 m channel in `apocalypse_test.scene` (the kit street's water side). RoadSystemTests cases: no carve
   under a span; no station where a span passes over another road; the deck's height along the span.
2. **Kit on decks**: RoadKit heights on spans; abandoned traffic and wrecks on a test bridge.
3. **Approaches**: embankment and viaduct ramps; piers.
4. **Manhattan's crossings**: a tool step (`tools/apocalypse_bridges.py`) builds each crossing above as a
   Road with its deck span. It uses the OSM bridge ways, deck heights from sources, and lanes from the tags.
   It joins the city's streets to the outskirts roads at the real landings. Each bridge gets a parametric
   structure first, then its landmark parts as they are modelled.
5. **Outskirts' crossings**: the same for the outer bridges (parametric girders and trusses only).
6. **Setting state and far view**: damage states and roadblocks; far meshes; a perf pass (state the GPU with
   every number).

## Open questions for you

- Which crossings stay passable in the setting (all intact; a few collapsed; one way out only)?
- Do the outer roads join the bridges at the real interchanges (the ramps OSM tags as links, which phase 4
  would bring back near the landings), or end at simple at-grade junctions?
- The tunnels: closed, flooded, or open as alternative routes?
