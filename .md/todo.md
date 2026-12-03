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
   streets); Hudson Yards' rail yard pit; load and frame cost of the roads measured.
3. **Buildings:** the piece plan ("Buildings: pieces, outlines and hollow shells" below; next step 5,
   interiors near the player only), then streaming assembled buildings with the cells (5), the other kits (6),
   landmarks (11). Stage 4 still to check in the engine.
4. **Streetscape:** species-matched street trees; street furniture as instanced layers (street lights, traffic
   lights and signs at junctions, hydrants, benches, bus shelters, subway entrances, newsstands).
5. **Play:** walkable collision, navigation, player start and routes (12).

### Engine

- [ ] A lean static mesh vertex (as `TerrainVertex` does) before kit facades multiply the geometry: every mesh
  vertex is the 264-byte `AnimationVertex`.
- [ ] Placement stretch: other meshes' normals lean slightly under an uneven stretch (instances transform
  normals by the placement matrix in Object.hlsl; a cofactor transform would fix it).

### Stages

- [ ] **10c. Roads everywhere as stitched mesh stamps** (plan in city_notes.md; steps 1, 3, most of 4, the
  brush part of 5 and step 6 done, see todo_history.md). Open:
  - Step 2: stamp placements in a terrain object layer (instancing, per-axis stretch, streaming, collider
    streaming, view distance per layer).
  - Step 4 rest: touching stamps joined into one outline (2D polygon union), only the outer edge stitched.
  - Step 5 rest: the road kit pieces (straight, corner, intersection, end) and a Road brush laying them
    along a stroke.
  - Grass and paint (step 6): not tried in the editor by hand yet; blades sample the footprint on their 1 m
    paint grid, so up to ~0.5 m of thinning blades can reach past a border.
  - From 10b, for the rest of the terrain near the player: the distant-terrain hand-over, and simplifying
    detail chunks (error-limited edge collapse, chunk-face vertices fixed) so flat detail ground stays low in
    triangles.

### Buildings: pieces, outlines and hollow shells (plan, 2026-12-02)

Steps 1-4 done (todo_history.md); the plan (pieces, assembly rules, interior options) is in buildings_notes.md.

- [ ] 5. Interiors near the player only: built and removed by distance with their colliders (today an
  interior is a per-building setting, built wherever it is on). Also: walk the stairs in play (0.18 m
  steps; the engine has no character step height), check the tower lobby's ceiling wedges at the core's
  top (shadow artifacts?).
- [ ] 6. "Modular" interiors: interior pieces and a room grid, room types by land use, the building tool's
  palette for interior pieces (stage 9).
- [ ] 7. The building tool on outlines: edges in the bay outlines, draw or edit an outline in the Scene View,
  set floors and tiers there; the rectangle (width, depth) as a four-edge outline (one assembler path).
- [ ] Later in the plan: the acute nose piece (a wedge tip's ground plinth pokes past the corner); plaster
  on the inside half of reveals; tiers for the city's setback buildings (the records have one roof height:
  needs the 3D building model or LiDAR roofs); move the road test's "City aerial" camera (now inside a
  tower).

### Road system (2026-11-30; phases 1-2 done 2026-12-01)

Proposal in city_notes.md; done parts in todo_history.md.

- [ ] Run `tools/city_streets.py --roads-only` where the city caches are (`.local/city/lanes`, `ground.npz`:
  not on the dev PC) so the city scene's highways and ramps lose their curbs; then re-export the roads and
  count the open curb lines again (1,469 before).
- [ ] Phase 4 rest: gore areas as painted islands (chevrons) rather than plain asphalt; the network build
  computes the corners twice (fills, then curbs: share them); roads crossing at a grade (carve depths of
  neighbouring roads differ); colliders added but not yet walked; curb cost unmeasured (captures were at the
  60 fps cap).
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
