# Stand-ins and fair visibility: tree and building impostors

Research of 2026-12-09, ahead of adding building impostors. The question: when something far away is drawn as a
stand-in (an impostor, a far mesh, a card), does a player at that spot stay exactly as visible as with the real
object there, for every viewer, both ways round?

Assumptions (user, 2026-12-09):
- **Players are drawn at every distance.** No distance cull for characters.
- **Players can zoom** (scopes, binoculars), so a far player can be many pixels tall.

This builds on [far_detail_and_visibility_research.md](far_detail_and_visibility_research.md) (2026-11-22:
terrain under actors, grass and bush cover, the important-actor render class). That doc covers terrain and ground
cover. This one covers **stand-ins**: tree impostors, building far levels, and the building impostors to come.

How the tree impostors are baked and drawn: [impostor_notes.md](impostor_notes.md).

Engine facts are from the code and `.md/` notes on 2026-12-09, with file references. Nothing here was rendered or
measured for this write-up. Outside sources are listed in section 10: mostly vendor docs, blogs and player forums.

## Contents

1. [The rule](#1-the-rule)
2. [How the engine does it today](#2-how-the-engine-does-it-today)
3. [Why better impostors cannot fix it alone](#3-why-better-impostors-cannot-fix-it-alone)
4. [Full detail around every character](#4-full-detail-around-every-character)
5. [Tree impostors: what to improve](#5-tree-impostors-what-to-improve)
6. [Building stand-ins: proposed design](#6-building-stand-ins-proposed-design)
7. [Zoom and texel density](#7-zoom-and-texel-density)
8. [Verification](#8-verification)
9. [Options and recommended order](#9-options-and-recommended-order)
10. [References](#10-references)

---

## 1. The rule

The fair-visibility rule (`engine_notes.md`, user, 2026-11-24): a far player is hidden by the same amount whether
seen from near or far, zoomed or not, on any machine, and both ways round. For stand-ins that means:

1. **The same place.** A stand-in blocks the view where the real object is, not where a simplified terrain or a
   flat card puts it.
2. **The same coverage, in the same places.** The same share of pixels blocked is not enough. The gaps have to be
   roughly where the real object's gaps are, at the depth the real object has.
3. **The same object.** Same prefab, same variant, same placement: never a different tree, never a building with
   different windows.
4. **Openings stay openings.** Glass, doorways and gaps in a crown that a player could be seen through stay
   see-through at every level.
5. **Nothing dynamic is baked.** Players, vehicles, doors and lights are always drawn as real objects, depth-tested
   against the stand-in.
6. **Symmetric.** If A can see B, B can see A, as far as the occluders between them decide it.

Rules 1-5 are about the stand-in itself. Rule 6 can't be met by stand-ins alone (section 3).

---

## 2. How the engine does it today

### Detail levels

- `FairVisibilityLod()` ([ScreenCoverage.h](../Engine/Core/Rendering/Lod/ScreenCoverage.h), on by default,
  `ENGINE_FAIR_LOD=0` off): the level depends only on world distance and placement scale. Zoom, resolution, the
  quality preset and the detail budget do not change it (`todo_history.md`, 2026-11-24).
- `DetailBudget::LayerLodScale` returns 1 under fair visibility, so grass reach and far-terrain levels are the
  same on every machine as well.
- Leaf-card levels are scaled to cover what LOD0 covers (`tools/match_lod_coverage.py`).

### Tree impostors

- Baked by `tools/bake_octahedral_impostors.py` (editor: Tools > Bake tree impostors): 8 x 8 views over the
  upper hemisphere at 128 px each; a colour atlas and a normal atlas. Crown-interior darkening (occlusion) is
  multiplied into the colour. The material gets `baseColor` 0.92 (`IMPOSTOR_TINT`), a hand-tuned match to LOD1
  brightness.
- The alpha cutoff is chosen so the views cover what LOD0 covers. The shader then uses a hashed per-pixel
  threshold (`ObjectMaterialSampling.hlsli`, `ObjectPrepass.hlsli`).
- Drawn as three quads through the crown centre, each with one of the three nearest views, dither-blended
  (`ObjectVertex.hlsli`, around line 381). No depth atlas: every pixel has the depth of its quad.
- Shadows received on the impostor are tested from a point 14 m toward the light, so the impostor doesn't shadow
  itself (`ObjectVisibility.hlsli`).
- Used past `farImpostorDistance` (4,000 m by default) in the far blocks
  (`TerrainManagerFarObjects.cpp`, `InstallFarBlockPlacements`).

**Placement, checked in `FarPlacements`** ([TerrainManagerFarObjects.cpp](../Engine/Core/Components/Terrain/Manager/TerrainManagerFarObjects.cpp)):

| Property | Kept? | Detail |
|---|---|---|
| Which placements | yes | Read from the same saved layers as the near cells; no separate far generator runs (the one generator that checks `context.farObjects` returns early for far cells). |
| Prefab and variant | yes | Each prefab has its own impostor (`<dir>/Impostors/<Tree>.prefab`). |
| Yaw, scale, stretch | yes | The placement is copied; only `asset` changes (to the last level, then the impostor). |
| Height | **no** | `SnapToFarSurface` moves each far placement by (far-terrain height − full-detail height), so it sits on the far tiles. Far tiles are one quad per 128 m cell, so this is metres on hills and valleys. Characters stand on the full-detail height. |
| Short-reach layers | **no** | Layers whose `viewDistance` ends inside the loaded cells (bushes, rocks, logs) and grass have no far form at all. |
| Single-level assets | **no** | An asset without a cheaper last level is left out of the far blocks unless it has its own cull distance. |

### Buildings (from `buildings_notes.md`)

- **Interiors** (floors, cores, furnishing) are built only within `interiorDistance` (400 m) of the game camera
  and in its view cone. Zoom never extends this. The stated reason: past 400 m a person in a window is "a few
  pixels at normal zoom".
- **Fake-interior glass** (`Assets/Shaders/BuildingInterior.hlsl`): beyond 400 m, windows show a ray-traced room
  painted on the pane. The pane is a surface at the glass, so **a player standing behind it is hidden**.
- **Far meshes** (`BuildingFarMeshes`): three levels at 200 m, 600 m and 1,500 m. Levels 0-1 keep the floor slabs
  and clear glass. **The last level, and every building without an interior, has opaque dark glass.**
- **Far cards**: one quad per facade module from the kit atlas, alpha 0 through glass and openings.
- **No building impostors yet.** About 391 unassembled skyline boxes and the "Far skyline" layer (past 5,500 m)
  are plain boxes.

### What breaks the rule today

| # | Break | Rule |
|---|---|---|
| B1 | Fake-interior glass hides a player in a room past 400 m. That player sees out normally. | 4, 6 |
| B2 | The last far-mesh level and buildings without an interior have opaque glass. | 4 |
| B3 | Far trees are shifted up or down onto the far terrain, so a crown can rise over or drop below a player. | 1 |
| B4 | Far terrain itself is a coarse chord: a ridge can appear or vanish in front of a player lying behind it. | 1 |
| B5 | Impostor depth is a flat plane through the crown centre; a player near the crown can sort in front or behind wrongly. | 2 |
| B6 | Impostor gaps match LOD0 in amount, not in place (hashed threshold, 8 x 8 views). | 2 |
| B7 | Bushes, rocks, logs and grass have no far form: cover near, none far. | 1 |
| B8 | Near trees sway; impostors don't, so gaps move differently over time. | 2 (small) |

B4 and B7 are covered in the earlier research doc (terrain islands, grass islands, fixed-reach cover).

---

## 3. Why better impostors cannot fix it alone

Choosing detail by distance from the **camera** is one-sided:

```
   A (hiding)          tree T          ...  4 km  ...          B (observer)
      ●  2 m  ─────────  🌳  ───────────────────────────────────  ●
   A sees T as LOD0                                    B sees T as its impostor
   (real gaps)                                         (baked gaps, other depth)
```

A looks out through the real crown; B looks in through the impostor. Unless the two block exactly the same rays,
one of them can see the other without being seen. A player comment found in the search puts the same point as: with
LOD scaling by distance, "the high-LOD tree right next to you might be far worse at concealing you" (source thread
not pinned down). Hell Let Loose, Squad and Arma players report the same with grass and bushes (section 10).

Better impostors (depth, more views, matched gaps) shrink the mismatch, but an image can't match a mesh ray for ray.
The mismatch matters most exactly where it decides a fight: cover right next to one of the two players.

---

## 4. Full detail around every character

**Proposal:** every object that can block a sightline picks its level by

```
lodDistance = min(distance to camera, distance to the nearest character)
```

so cover close to **any** player (trees, bushes, terrain, building interiors) is drawn at full detail by every
client, whatever the camera distance or zoom.

Why this restores symmetry:
- Cover near the observer: full detail for the observer (as today), and now for the hider too (it is near a
  character).
- Cover near the hider: full detail for both, for the same reason.
- Cover in the middle, far from both: a stand-in for both, the same level on every client. The remaining mismatch
  is two different baked views of one object from opposite sides. That is small, and it can't hide anyone standing
  right behind it.

It still fits the fair-visibility rule: the level depends only on world positions, never on zoom, resolution or
machine.

It also generalises the earlier doc's terrain islands and grass islands (its options 3B and 4A) to every occluder,
and it fixes B1 too: open a building's interior when any character is within `interiorDistance`, not only the
camera.

**What it needs:**
- Every character's position on every client (true under the assumption that characters are drawn at all
  distances).
- Far blocks, terrain tile selection and the grass generator must accept extra detail centres besides the camera.
  Far blocks are built per 128 m cell, so an anchor would force the cells under a radius (say 30-50 m) back to
  their near representation.
- Within an anchor, no `SnapToFarSurface` (the terrain there is full detail too).
- A cap and an order for many characters in view (nearest first, then by on-screen size at the reference camera,
  since zoom must not change it).

**Cost:** unmeasured. It grows with characters in view, not with world size. Rough upper bound: a 40 m radius holds
tens of trees and a few hundred bushes per character, against the thousands of trees the forest walk already
draws near the camera.

---

## 5. Tree impostors: what to improve

With section 4 in place, impostors only stand in for cover with no character near it, so their accuracy matters
less for fairness and more for looks. In order of value:

| Change | Fixes | Notes |
|---|---|---|
| **Depth atlas + per-pixel depth** | B5; ground intersection; fog and received shadows at the real surface | Bake view-space depth beside colour and normal; the pixel shader writes depth. Unreal's Impostor Baker calls it Pixel Depth Offset, Unity HDRP impostors do the same. The surface only moves back from the quad: with reverse-Z use `SV_DepthLessEqual`, which keeps early depth rejection. The 14 m shadow-receiver offset in `ObjectVisibility.hlsli` could then shrink to the real depth. |
| **Occlusion out of the colour** | The 0.92 tint and the occlusion floor as hand-tuned fixes | Bake albedo without darkening; occlusion and translucency into a third atlas (or the normal atlas's spare channels) and let lighting use them. |
| **Gap placement** | B6 | Bake coverage per pixel at the cutoff instead of a hashed threshold, or more views (12 x 12) where crowns are sparse. Only matters for cover in the middle of a sightline once section 4 exists. |
| **Crown sway** | B8 | A low-frequency whole-quad offset driven by the foliage wind at the crown height. Looks only. |
| **No height snap near characters** | B3 | Comes with section 4. Elsewhere, the snap is right for looks (trees on the drawn hills). |
| **Full sphere** | Wrong views from below (valley looking up at a ridge) | Not needed for the current maps. |

---

## 6. Building stand-ins: proposed design

Picture impostors (octahedral, like the trees) are the wrong tool for buildings where a player can be. They are
flat with one depth, their windows would be painted pixels, and a building is large on screen at the switch
distance. The design below keeps geometry where it matters and uses pictures only for sealed boxes.

### 6.1 Shell: one merged mesh per block

- Beyond the last far-mesh level, merge each block of buildings into one simplified mesh with a baked atlas
  (colour, normal, roughness). This is Unreal's World Partition HLOD "Simplified Mesh" layer with "Merge
  Materials". Here it can build on the far meshes and the per-kit far-card atlases.
- Bake from the kits' own materials so lighting matches the near building, without a tint like the trees'.
- **Windows are cut-out holes** (alpha 0 in the atlas, as the far cards already do), never painted glass.
- Cache key and rebake as for far meshes (`BuildingFarMeshKey`).

### 6.2 Behind every window: a fake interior at the right depth

This is the core of the design and fixes B1 and B2 on its own.

- Change `BuildingInterior.hlsl` to output the depth where its ray hits the back wall, floor or ceiling, instead of
  the pane's depth. With reverse-Z the hit is always farther than the pane, so `SV_DepthLessEqual` keeps early depth
  rejection.
- Room boxes use the building's real storey heights and floor slabs (`floorLevels`, the kit's storeys), so the fake
  floor is where the real one is and a standing player's feet meet it.
- A player in the room is then depth-tested against the fake room and is visible through the glass at every
  distance, under the same glass reflection and Fresnel as near.
- Use the same shader at every level where the interior isn't built: the near shell past 400 m, far meshes,
  far cards, the block mesh. Nothing then changes at a switch.
- Replace the opaque dark glass of the last far level with it.

### 6.3 Fake furniture and blinds

`BuildingInterior.hlsl` picks furniture and blinds from a hash per room; the real interior comes from the kit's
furnishing. A fake desk that writes its own depth could hide a player the real room would show.

| Option | How | Trade-off |
|---|---|---|
| **A. Colour only (recommended to start)** | Furniture and blinds shade the pixel but depth stays at the back wall or floor | May show a player slightly more than the real room (in front of a fake desk), never less. |
| B. Real layout | Feed the room's actual furniture boxes (from `BuildingModulePlacement`) to the shader | Exact; more data per building and more work. |
| C. No fake furniture | Empty rooms at distance | Simple and exact for visibility; rooms look bare. |

Blinds: if a real room can have closed blinds, the fake one must match it, or blinds must be colour only (option A).

### 6.4 Picture impostors only where nothing can be behind them

Octahedral impostors (the tree bake with a depth atlas) for buildings with no openings a player can be behind:
the unassembled skyline boxes, the "Far skyline" layer past 5,500 m, and solid towers. Mark this per building (for
example a `sealed` flag on the record) so the bake tool picks the right kind.

### 6.5 Interiors around characters

With section 4: build a building's interior while any character is within `interiorDistance` of it, not only the
camera. The fake interior (6.2) is then only the fallback for empty buildings.

---

## 7. Zoom and texel density

Levels are chosen by distance only (section 2), so a scope shows the far level, magnified. Each stand-in's detail
has to hold up at the **maximum** zoom, not at the reference camera.

Projected size at the reference camera (60 degrees vertical, 1,080 px): about 935 px per metre divided by the
distance in metres.

| Object | Distance | 1x | 4x | 8x |
|---|---|---|---|---|
| Player, 1.8 m | 400 m | 4 px | 17 px | 34 px |
| Player, 1.8 m | 1,000 m | 1.7 px | 7 px | 13 px |
| Player, 1.8 m | 4,000 m | 0.4 px | 1.7 px | 3.4 px |
| Window, 1.5 m wide | 1,500 m | 0.9 px | 3.7 px | 7.5 px |
| Tower, 100 m | 1,500 m | 62 px | 250 px | 500 px |
| Tree, 20 m | 4,000 m | 4.7 px | 19 px | 37 px |

So:
- Tree impostor views at 128 px still hold at 8x past 4 km.
- A building block atlas needs about 1 texel per window column at the maximum zoom over its range. Set the game's
  maximum zoom first (a project setting), then size the atlas from it.
- A player 1 km away is recognisable through an 8x scope (13 px). The 400 m interior distance was set for 1x and
  no longer holds; with 6.2 and 6.5 the distance stops mattering for visibility.

---

## 8. Verification

A fairness capture test (with `GameBackendCapture`; the tests guide in `.claude/rules/tests.md`):

- A mannequin (stand-in character) at fixed spots: behind a tree crown, at a window inside a building, prone in
  grass, lying behind a ridge.
- Two cameras per case, A at the mannequin's side and B at 100, 400, 700, 1,500 and 4,000 m, at 1x and the
  maximum zoom; then swapped (a second mannequin at B, seen from A).
- Output per case: the share of mannequin pixels visible (an object-ID or stencil mask). Fail when a stand-in
  level differs from the same view with the real objects forced (`ReviewLodPosition` / the LOD cycle scene can
  force levels) by more than a tolerance, or when A→B and B→A differ.
- Extends `TestInteriorVisibility` for the building cases.

For looks: the switch-distance brightness A/B (`tools/capture_view.py` compare) as a pass/fail figure, instead of
tuning `IMPOSTOR_TINT` by eye.

---

## 9. Options and recommended order

| # | Change | Fixes | Size |
|---|---|---|---|
| 1 | **Depth-writing fake interior** (`BuildingInterior.hlsl`, real storey heights, colour-only furniture) used at every level, replacing the far opaque glass | B1, B2 | Small-medium |
| 2 | **Fairness capture test** (section 8) | Measures every other item | Small-medium |
| 3 | **Full detail around characters**: interiors first (cheap: `UpdateInteriors` takes extra centres), then trees and far blocks, terrain, bushes and grass | B1, B3, B4, B7; symmetry | Large |
| 4 | **Building block stand-in** (merged shell, cut-out windows, baked atlas sized for the maximum zoom) | Draw cost past the far meshes, without breaking 1 | Medium-large |
| 5 | **Tree impostor depth atlas** + occlusion out of the colour | B5; the tint fudge | Medium |
| 6 | Octahedral impostors for sealed buildings and the skyline | Far skyline looks | Medium |
| 7 | Gap placement, crown sway, full sphere | B6, B8 | Small each; later |

1 comes before any building impostor: it fixes the current far levels, and the block stand-in (4) reuses it. 2 comes
early so every later step is measured, not tuned by eye. 3 is the only fix for symmetry (rule 6) and is the main
engineering work.

Decisions for the user:
- The game's maximum zoom (sets atlas sizes and the test's zoom).
- Fake furniture: option A, B or C (6.3).
- The rule "characters are drawn at all distances and zoom never hides them" as a project rule in `AGENTS.md` or
  the fair-visibility entry of `engine_notes.md`.

---

## 10. References

### Engine (2026-12-09)
- `Engine/Core/Rendering/Lod/ScreenCoverage.h` (`FairVisibilityLod`), `Engine/Core/Rendering/Lod/DetailBudget.h`
- `Engine/Core/Components/Terrain/Manager/TerrainManagerFarObjects.cpp` (`FarPlacements`, `SnapToFarSurface`,
  `FarImpostorAsset`, `InstallFarBlockPlacements`)
- `tools/bake_octahedral_impostors.py`; `Engine/Editor/Tools/ImpostorBakeWindow.cpp`
- `Engine/Core/Shaders/Object/ObjectVertex.hlsli`, `ObjectMaterialSampling.hlsli`, `ObjectPrepass.hlsli`,
  `ObjectVisibility.hlsli`, `ObjectFades.hlsli`
- `Engine/Core/Assets/Shaders/BuildingInterior.hlsl`; `Engine/Core/Graphics/DepthConvention.h` (reverse-Z)
- `.md/buildings_notes.md` (Far meshes, Far cards, Interiors by view, Fake interiors); `.md/engine_notes.md`
  (Fair visibility); `.md/todo_history.md` (2026-11-24, levels chosen per view and per machine; far levels thinner
  than LOD0)

### Impostors and depth
- Ryan Brucks, *Octahedral Impostors* (shaderbits, 2018; the Fortnite technique; original not retrieved, cited by
  the sources below): https://shaderbits.com/blog/octahedral-impostors
- 80.lv, *Impostor Baker for UE4* (Pixel Depth Offset from captured depth): https://80.lv/articles/impostor-baker-for-ue4/
- Epic, Impostor Baker plugin: https://dev.epicgames.com/documentation/unreal-engine/impostor-baker-plugin-in-unreal-engine
- Unity Industry Toolkit, Bake Impostor (depth offset in HDRP):
  https://docs.unity3d.com/Packages/com.unity.industry.toolkit@3.1/manual/Actions/Autogenerated/BakeImpostor.html
- Meep engine, octahedral impostor README (depth written, impostors in shadow maps):
  https://unpkg.com/@woosh/meep-engine@2.124.2/src/engine/graphics/impostors/octahedral/README.md
- arycama, *Imposter Baking and Rendering* (parallax, 3-frame blend, PDO): https://arycama.github.io/2024/10/05/Imposters.html
- Alan Zucconi, *Shader Showcase Saturday #7: Billboard Impostors*: https://www.alanzucconi.com/2018/08/25/shader-showcase-saturday-7/
- NVIDIA, *GPU Gems 3*, ch. 21 True Impostors:
  https://developer.nvidia.com/gpugems/gpugems3/part-iv-image-effects/chapter-21-true-impostors

### Depth output
- shader-clippy, SV_Depth vs conservative depth: https://nelcit.github.io/shader-clippy/rules/sv-depth-vs-conservative-depth
- Dawn/Tint, fragment depth extension: https://dawn.googlesource.com/dawn/+show/main/docs/tint/extensions/fragment_depth.md
- gamedev.net, SV_Depth disables early Z:
  https://gamedev.net/forums/topic/701173-pixel-shader-self-calculated-depth-value-is-not-correctly-witten-in-depth-buffer/

### Building HLODs
- Epic, World Partition Hierarchical Level of Detail (merged and simplified mesh layers, merged materials):
  https://dev.epicgames.com/documentation/unreal-engine/world-partition---hierarchical-level-of-detail-in-unreal-engine
- Unity forum, HLOD and streaming octahedral impostors (MegaCity):
  https://discussions.unity.com/t/hlod-streaming-octahedral-impostors-using-megacity-subscenes/742223

### Fairness reports (player forums and press; anecdotal)
- Hell Let Loose, foliage culling and long shots: https://steamcommunity.com/app/686810/discussions/0/4712410385453872535
- Bohemia tracker, seeing through trees by changing a setting: https://feedback.bistudio.com/T122490
- Player.One, PUBG wants parity between low and high settings:
  https://www.player.one/playerunknown-interview-parity-low-high-graphics-battlegrounds-121445
- PC Gamer, Arc Raiders foliage by setting:
  https://www.pcgamer.com/games/third-person-shooter/psa-look-out-sweaty-pvpers-arc-raiders-foliage-looks-a-little-different-depending-on-your-graphics-settings
- 80.lv, vegetation placement in fast multiplayer shooters:
  https://80.lv/articles/level-design-tips-for-placing-vegetation-in-fast-paced-multiplayer-shooters
- War Thunder forum, minimum graphics in ground battles: https://forum.warthunder.com/t/isnt-min-graphics-in-ground-rb-just-not-fair/321169
