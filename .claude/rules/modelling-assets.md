---
paths:
  - "tools/blender/**"
  - "tools/*model*.py"
  - "tools/apocalypse_*.py"
  - "tools/PropCook/**"
  - "**/*.blend"
  - "**/ATTRIBUTION.md"
---

# Modelling assets (user rule, 2026-12-03)

- Model meshes in Blender when it is installed, driven headless by script (`blender --background --python
  <script>`), not by hand-written triangle generators. Blender gives subdivision surfaces, bevels, booleans, UV
  unwrapping and texture baking; a plain Python generator gives faceted, samey shapes. Look for it first:
  `C:\Program Files\Blender Foundation\Blender <version>\blender.exe` (use the newest; 5.2 and 4.2 were
  installed on 2026-12-03) or `blender` on the PATH.
- If Blender is not installed, say so to the user before modelling anything and ask whether to install it or to
  fall back to a generator; do not fall back silently.
- Each model is its own asset built to a real reference (dimensions and shapes of a specific real object, no
  brand marks), not one template stamped out with different numbers. Keep the `.blend` as the source of record
  beside the script that builds it (large sources under `.local/` when they should not be in git), so a person
  can open and refine it by hand; the engine assets (native `.mesh` detail levels, KTX2 textures, materials,
  prefab) are cooked from its export (`tools/PropCook`, `tools/TextureCook`).
- Before modelling a real-world object from scratch, look for an existing scan or model of it under a
  licence that allows use in the game (CC0, or CC Attribution with the author credited; never
  NonCommercial or unclear licences): Poly Haven, then Sketchfab's catalogue (its search API is open;
  downloads need an account, but many models are mirrored in Objaverse on Hugging Face, which needs none).
  Render each candidate before using it (`tools/blender/preview_model.py`) and record title, author,
  licence and page beside the download and in the asset folder's ATTRIBUTION.md. A found model is then
  cleaned up, scaled to real dimensions, given detail levels and variants in Blender; model from scratch
  only what cannot be found, and tell the user which it is.
- Work from reference images, not from memory. Before modelling, collect references of the real object
  into `.local/reference-images/<set>/<model>/` (a side, front, rear and three-quarter view at least, plus
  close-ups of the parts that carry its character: for a vehicle the nose and lights, wheels, door and panel
  lines, interior); freely licensed photos (Wikimedia Commons) or the user's own. Note the source of each
  in a `sources.md` there. References are for looking at, never copied into assets.
- Aim for 85-90 % accuracy to the references: overall proportions and silhouette, and every line a person
  would notice missing (on a vehicle: hood, trunk, door and fender shut lines, window shapes and pillars,
  bumpers, lights, grille, mirrors, handles, wheel design). Render the model from the same angles as the
  references and compare them side by side at each stage; list what differs and fix it before moving on.
  Say what is still off when showing the model.
- Realistic look is the target: smooth panels, modelled detail where the player can get close (a vehicle's
  seats, dashboard, wheels), baked or scanned textures. Show one finished model in its inspection scene and
  get the user's go-ahead before making the rest of a set.
- Detail levels (user rule, 2026-12-04): take them from `tools/lod_policy.py`, not per-tool numbers. A
  model under 1,500 triangles has one level; under 6,000 two. A reduced level keeps at least a quarter of
  the level before it and the silhouette; never one that collapses to a few dozen triangles (it vanishes
  at 15 m). Levels switch by size on screen, never nearer than 40 m / 120 m (the target is an RTX 4090
  at 1440p). Only models placed in the tens of thousands (kit modules, scatter) keep a far level below
  those counts (`mass=True`).
- Generators stay right for what is truly parametric (building kit modules, rocks, road pieces).
