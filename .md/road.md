# Roads

Open road work and its progress: the road system (`Road`, `TerrainTrailNetwork`, `RoadCurbs`), city curbs,
the road kit. Moved here from todo.md on 2026-12-10. How curbs are built (chain, cut, heal) and the road
system proposal are in city_notes.md ("Curb lines: chain, cut, heal", "Road system proposal"); finished items
are in todo_history.md ("Road system" headings).

## Status (2026-12-10)

Road system phases 1-2 done 2026-12-01; highways without curbs, gores, grade, corners computed once, T ends
and the cross-section preview done 2026-12-03; curb cutting in other roadbeds and healing 2026-12-09.

City curb faults, 3,037 roads, measured offline (see "Measuring" below):

| Date | Change | Open curb ends not at a highway | Curb > 0.5 m inside a curbed bed | Closed lines |
|---|---|---|---|---|
| 2026-12-09 | Cut and heal, single cuts undone | 434 | 2,169 m | 3,209 |
| 2026-12-10 | Along-edge heal (`HealRoadCurbGaps`, gaps up to 8 m along a bed's edge) | 392 | 1,716 m | 3,226 |
| 2026-12-10 | Sub-corners only where the join stays on the third road's real edge | 386 | 1,600 m | 3,228 |

The 2026-12-09 row is remeasured with today's `faults.py` (an end within 1.5 m of a highway's bed counts as
at the highway); city_notes.md's older table used another script, so its numbers differ. Curb build time
stayed at 370-450 ms on this PC (3 runs each). Regression tests added: `TestBusyNodeCurbs`,
`TestSideBySideCorner` (RoadSystemTests).

## Open

- [ ] **City curb faults left** (386 open ends, 1,600 m inside beds). Kinds:
  - Straight curb segments over 3 m lying in a bed: about 1,120 m of the 1,600 (edge pieces 646 m, corners
    477 m; `spots.py` ranks clusters). One cause found, not fixed: at a node on a road's inner vertex,
    `makeArm` takes `At(s)`'s direction for both arms, so the arm leaving backward runs along the next
    segment, reversed. Road 115 bends 33 degrees where 122 ends, at (890.8, 4762.9): its arms read 180 degrees
    apart, its back arm 1.3 degrees off 122, so the node gets no corners, and its outer edge resumes at the
    mitre point, 3.3 half-widths out, inside 122's bed.
    Tried 2026-12-10 and reverted: arms from the segment they run along, edge pieces ending on their own
    segment's edge instead of the mitre, a zero-length cut at straight joins, chords under 8 degrees counted
    as leaving the same way. Best totals (open ends 385 -> 368, in beds 1,601 -> 1,516 m), but the node logic
    was tuned on the old arms: the 551/552 pair grew a median nose, a curb cut through a bend's wedge at
    (-228, 5283), stubs into the bed at (1669, -7017), and the five-road node at (1954.2, 3435.9) lost its
    island again. Without the arm fix the rest was neutral (389 / 1,571 m). Next: fix the arms and re-tune
    those junction cases against them (each as a RoadSystemTests case).
  - Cuts undone because their ends do not heal (the other curb ends 2-6 m away, and the gap leaves the
    bed's edge):
    - busy junctions: several roads crossing in one spot, divided roads entering a cross street;
    - two collinear roads end to end with caps (a width step, e.g. x 1,505, z -7,504);
    - a tiny capped road lying over another;
    - short open stubs poking into a bed where overlapping side-by-side roads meet a node (roads 551/552 at
      (1751.8, -7751.0));
    - shallow grazes where a curve runs just inside a neighbouring bed.
  - Curbs ending 4-15 m short of a highway's edge (57 after the 2026-12-09 fix): mostly a road continuing
    end to end into a narrower ramp, where the curb rightly ends with the road.
  - Road ends inside another road's bed but more than `JoinDistance` (1.5 m) from its centre line, so not
    joined: 14 in the city.
- [ ] **Distant terrain over the carved roads** (found 2026-12-10 placing decals, `.local/decals/test`):
  in road_test's "Crossroads view" the drawn road is the distant terrain's mesh at the uncarved height
  (2.00 m at (5, -36)), about 0.15 m above the carved near cell (1.85 m: heights, field and the volume
  chunk all agree). With `farRadius` 0 and `archiveFarTerrain` off the carved road shows and a 1 cm decal
  sits on it; with them on, anything less than ~0.15 m above the carved road is hidden. Either the near
  cut (`SetNearStitchCuts`) misses the road or the far volume is built from uncarved heights. Also check
  whether the curbs' reveal reads right while this is so.
- [ ] **Curb build cost:** cutting curbs in roadbeds raised the city's curb build from about 55 to about
  245 ms (load time, measured 2026-12-09 on another PC; 370-450 ms here). A distance pre-check per span
  would skip most samples.
- [ ] **Colliders on the curbs:** added but not yet walked (Play in the road test, walk up and along a curb
  and round a corner).
- [ ] **Check by hand in the editor:** the Road inspector's cross-section strips (a preset, a custom spec,
  end lanes); gore settings and grade length editing live; dragging a road's end with a T on it.
- [ ] **Road kit follow-ups** (RoadKit parts, anchors, groups and scattered rows done 2026-12-03): colliders
  on kit items; a moving benchmark; the row properties checked by hand in the inspector.

Elsewhere: worn streets (paint wear, cracked asphalt) stay in todo.md under "Later: the setting".

## Measuring

Offline, never in the city scene. Tools in `.local/roads/faults/`:

1. `python .local/roads/faults/export_roads.py Engine/Core/Assets/Scenes/Apocalypse/manhattan_apocalypse.scene .local/roads/faults/city_roads.txt`
   (every `Road` as `lanes|x z ...`, `#nocurbs ` before uncurbed roads).
2. `ROAD_CITY_ROADS=<that file> ROAD_CURB_DUMP=<folder> build/RelWithDebInfo/RoadSystemTests.exe`: writes
   `city.txt` (roads, curb lines) and `city_parts.txt` (corner, cap and edge pieces and the chained lines,
   to trace a curb to its source).
3. `python .local/roads/faults/faults.py <roads> <folder>/city.txt [--list N]`: the counts above;
   `spots.py` ranks inside-bed clusters; `view.py <roads> <dump> cx cz half out.png` draws a box (curbed
   beds grey, uncurbed blue, closed curbs red, open orange with ends marked).

An A/B is a temporary `std::getenv` switch in the code, two dumps, `faults.py` on each and `view.py` on the
clusters that changed; remove the switch afterwards.
