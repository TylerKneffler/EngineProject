# Agent instructions

## Components and scene scripts

- Keep reusable mechanics in `Engine/Core/Components`. A component may appear in only one bundled scene and still be reusable; judge its behavior, not its use count.
- Self-contained features built on the base systems (grass today) live in `Engine/Core/Features/<Name>`, with the feature's components, renderer helpers and stats together. Base systems (`Components`, `Rendering`, `Scene`, `Runtime`) must not include `Features`; they reach a feature through hooks or registered type names. Only the composition points may: `SceneSerializerRegistry.cpp` (register feature components there; the Engine is a static library, so self-registering statics can be dropped by the linker), the applications and editor, and scene scripts. Renderer mechanisms a feature merely uses (vegetation bend capsules, foliage wind, the ground-cover shadow budget) stay in `Rendering`. Per-scene feature state lives with the feature (e.g. `GrassStats`), not on `SceneRenderer`.
- Content such as asset paths and tuned presets belongs to scene scripts, not engine code (for example `Scripts/Grass/MeadowGrass`, applied through `TerrainManager::SetObjectLayerSetup`).
- Put scene-specific timing, animation-to-IK transitions, object choreography, and demo triggers in `Engine/Core/Assets/Scripts`, grouped by feature.
- Portal and warp demo timing belongs in `Engine/Core/Assets/Scripts/Portals` and `Engine/Core/Assets/Scripts/Spatial`. Keep `SpatialManipulator` focused on reusable portal and warp mechanics.
- Preserve compatibility components such as `CameraTrack` when they maintain serialized scene behavior, even if only one bundled asset uses them.

## Editor-first content and settings (user rule, 2026-11-25)

- Every change to content or a scene must be something a user could also make by hand in the editor. A script or
  tool may do it today (e.g. `tools/build_landscape_demo.py`, a scene script), but the result is ordinary,
  serialized scene data (objects, components, properties, assets) that the editor shows and edits, not state
  that only exists while the script runs.
- Every setting or tunable parameter (distances, densities, strengths, thresholds, toggles) is reachable as a
  scene setting, a project setting or an object/component property, saved with the scene or project and shown
  in the inspector. No magic numbers in code for things a user would tune; a code constant is fine only as the
  property's default.
- Environment variables (`ENGINE_*`) are for A/B runs, debugging and captures only. They may override a
  property for a run, never be the only way to set it.
- New terrain editing features go into brush settings (`.brush` sections), not standalone tools.
- When adding a feature, check it end to end in the editor: the property appears, edits apply live or on
  reload, and undo/save round-trip it.

## Tests

- Keep tests in `.local/tests`, with lowercase `tests`. Do not create `Engine/Tests`.
- `CMakeLists.txt` uses `ENGINE_LOCAL_TEST_ROOT` for optional regression tests. Guard new test targets with a source-file existence check so a checkout without ignored local tests still configures.
- `.local` is generally ignored. Add a narrow `.gitignore` exception when a test must be committed with a change.

## Modelling assets (user rule, 2026-12-03)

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
- Generators stay right for what is truly parametric (building kit modules, rocks, road pieces).
