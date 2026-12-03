# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

## City scene: Manhattan

Goal: a good base city first: a playable Manhattan, intact and as it stands today, built from open survey data,
dressed with ground, streets, facades, street furniture and LOD from street level to the skyline. The
destruction theming comes later ("Later: the setting" at the end); base work keeps its hooks (a damage state per
building record, road wear, a spare paint layer). Measurements, data sources, the ground paint, road and mesh
stamp plans are in city_notes.md; building design in buildings_notes.md.

### Base city: next, in order (2026-12-01)

1. **Roads finished** ("Road system" below): the curb leftovers; junction surfaces (the ground inside curb
   corners and in a Y's gore is not roadbed yet: phase 4 fills and grades it); markings on far tiles; city
   highways without curbs; the rest of phases 4-5.
2. **Ground:** paved plazas painted as such (Parks feature codes); textures for asphalt and concrete (plain
   colours today); street-level clutter in the footprint data (kiosks, subway entrances standing in Times Square
   streets); Hudson Yards' rail yard pit.
3. **Buildings:** the piece plan is done (outlines, hollow shells, interiors, floor kits, streaming, the
   building tool's bays, outline and interior modes: 2026-12-03, todo_history.md); next the other kits (6),
   landmarks (11), and towers over 60 m assembled too (today boxes in the always-loaded skyline layer: they
   need a far form that reaches the whole island, the distance rings' merged shells). Follow-ups below.
4. **Streetscape:** species-matched street trees; street furniture as instanced layers (street lights, traffic
   lights and signs at junctions, hydrants, benches, bus shelters, subway entrances, newsstands).
5. **Play:** walkable collision, navigation, player start and routes (12).

### Buildings: follow-ups (pieces, outlines and hollow shells done 2026-12-03)

Steps 1-6 of the plan are done (todo_history.md); the plan and how it works are in buildings_notes.md.

- [ ] Check the interior tool by hand in the editor (pick, drag, turn, replace, room type, place, Delete;
  undo, save and reload; a streamed city building's edits written to its cell's .buildings file).
- [ ] Check the building tool's outline mode by hand (drag, add and remove points, edge kinds, floors, add
  and remove a tier, redraw; a rectangle made an outline; undo, save and reload).
- [ ] Outline mode, rest: courts not editable; no "make this edge the front"; no snapping to neighbours.
- [ ] The Python prefab path still lays rectangles the old way (`building_kit.assemble` / `assemble_tower`,
  used by `tools/city_kit_test.py`: party walls as bays, one roof slab): retire it with the prefab buildings
  or lay them as outlines like the engine (one path since 2026-12-03).
- [ ] Kit authoring (stage 9 rest): a kit browser (pieces by role, thumbnails); snapping hand-placed pieces to
  a building's bay grid. "Extract building to prefab" (stage 8) for enterable hero buildings.

### Road system (2026-11-30; phases 1-2 done 2026-12-01)

Proposal in city_notes.md; done parts in todo_history.md.

- [ ] Check parking stalls by hand in the editor (road kit tool K: drag a stretch out, drag its ends, side and
  stall length, Delete; the inspector's "Parking stalls"; undo, save and reload). Angled or perpendicular
  stalls (wider lanes, lots) are not done.

- [ ] Run `tools/city_streets.py --roads-only` where the city caches are (`.local/city/lanes`, `ground.npz`:
  not on the dev PC) so the city scene's highways and ramps lose their curbs; then re-export the roads and
  count the open curb lines again (1,469 before).
- [ ] Phase 4 rest: gore areas as painted islands (chevrons) rather than plain asphalt; the network build
  computes the corners twice (fills, then curbs: share them); roads crossing at a grade (carve depths of
  neighbouring roads differ); colliders added but not yet walked.
- [ ] Phase 5 rest: a bake (today the carve, paint and curbs are derived from the Roads at load, editable as
  Roads); preset thumbnails or a cross-section preview in the inspector; a T end follows its road's length
  share, so it slides when the road gets longer or shorter (keep its distance from the nearer end instead?).

### Later: the setting (destruction and post-apocalyptic theming)

Not now: these come after the base city above is in good shape (user, 2026-12-01). Collected here so base work
leaves room for them.

- [ ] **Ruin and decay (was stage 10):** collapsed or broken-off buildings (cut heights plus rubble), collapsed
  upper floors, damaged facades, rubble and abandoned cars along streets, flooded low ground (sea level rise from
  the DEM), dust haze (~4-8 km visibility) and ash. The damage state per building record (stage 4) is the
  cheapest source of visual variety. Rubble piles, craters, sinkholes, collapsed street sections and exposed
  subway trenches use the terrain detail and mesh stamps (10a, 10c).
- [ ] **Overgrowth:** the grass and foliage systems seeded from street trees and parks; grass allowed back onto
  chosen roads and stamps (`growOnStamps`); heavier weeds through the lushness channel.
- [ ] **Worn streets:** road paint faded and broken (`Road` wear: the base city uses 0.1, `city_streets.py`
  `ROAD_WEAR`; 0.35 read broken), cracked asphalt; dead trees and stumps from
  the census (1,802 and 1,194).
- [ ] **Interiors:** gutted and burned variants of the fake interiors (stage 7).
- [ ] **Ground:** a rubble layer for collapse zones (the gravel paint layer).

## Editor modeling tools (2026-12-01)

The mesh edit mode already has extrude, inset, bevel, loop cut, split edge, delete, duplicate faces,
weld selected, fill, bridge, transform with snapping, UV unwrap/pack and a UV map editor (one mesh at a
time; an object has one Mesh and one Material, no slots). Order agreed: 1, 3, 2, 4.

All four phases are done (2026-12-01; descriptions in todo_history.md). Open:

- [ ] Check by hand in the editor: Combine into mesh (menu, window, undo, save and reload; a combined
  object's prefab output), Merge materials on a textured kit building (atlas size vs. cell clamp, mip
  bleed at a distance), each Mesh tool (undo, save), Mesh boolean.
- [ ] Weld modes for selected vertices (at centre, at last).
- [ ] Combine: cells clamp at the cell size, so a uv range spanning many tiles loses resolution.
- [ ] Knife cuts along a whole plane through the selected faces, not just between the two clicks.
- [ ] Normals are not recomputed after smooth, soft or symmetric moves (as with Transform).
- [ ] Booleans: LOD levels are dropped (the report says so); no Hierarchy context entry; booleans inside
  mesh edit mode (selected faces as the cutter).
