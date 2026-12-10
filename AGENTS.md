# Agent instructions

C++17 game engine and editor for Windows x64 (DX11, DX12 and Vulkan renderers, scene editor, C++ scene
scripts, terrain/foliage/grass systems, a Manhattan city scene, portals and spatial warps, MMD assets;
`main` holds every feature, see Git below). `README.md` covers the user-facing build;
this file is what an agent needs on top of the code. Read the task guide that matches your task (bottom)
before starting it.

## Build

- Configure once: `cmake --preset debug` (Visual Studio 2022, one multi-config tree in `build/`).
- Build with the **devoptimized** preset (RelWithDebInfo); the `debug` configuration fails on bc7enc:
  `cmake --build --preset devoptimized --target Editor --parallel`
  Binaries land in `build/RelWithDebInfo/` (Debug/Release configs in `build/Debug/`, `build/Release/`).
  Always pass `--target`; a bare build compiles everything.
- Tests and tools are `EXCLUDE_FROM_ALL`: build each one by name (`--target DetailBudgetTests`). A preset
  build leaves them stale.
- Vulkan SPIR-V is compiled at build time (target `VulkanShaders`); DX11/DX12 compile HLSL at startup.
- Python tools in `tools/` run with the system `python`; they build scenes and assets, see each script's
  docstring.

## Check scenes and captures

- Check rendering changes in these scenes: `Scenes/terrain/grass_test.scene` (terrain, grass,
  foliage), `Scenes/terrain/landscape_demo.scene` with `--viewpoint ForestEdge` (or another saved
  viewpoint: Vista, ForestFloor, Trail, Cliffs; the whole landscape with forests, trees at every LOD and
  impostors), `Scenes/Roads/road_test.scene` view "City excerpt" (city roads, curbs, paint). grass_test is
  generated: rebuild it with `tools/build_grass_test_scene.py` when missing.
- Run captures with `--backend vulkan`. DX11 recompiles `Object.hlsl` with fxc at startup (minutes per entry
  point after a shader edit) and looks hung at "loading scene".
- Performance numbers measured here count (this PC is a target-class machine); state the GPU next to every
  number written into the notes or todo.
- When working through `.md/todo.md`, prefer implementable feature items over perf/profiling items.

## Verifying a change

- Build the touched targets and run the matching tests in `.local/tests` (see the tests guide).
- Visual changes: capture with `GameBackendCapture` (rebuild it first, see the tests guide) on one of the
  scenes above and look at the image (`tools/capture_view.py` converts it, and compares two runs). Say what
  you could not check.
- Shader refactors meant to keep behaviour: `tools/shader_hash_compare.py` before and after must report
  IDENTICAL.
- Editor features: the property appears in the inspector, edits apply, undo and save round-trip it.

## Scratch output (`.local`, logs, build trees)

`.local` once reached 321 GB of forgotten run output (raw frames, profiler dumps, logs). Clean up after
yourself as part of the task, not later:

- Put run output in `.local/<topic>/<tag>/`. Nothing at the repository root (root logs end up in git) and no
  loose files at the top of `.local/`.
- Raw frames (`.ppm`, 6-25 MB each) are for looking at once: convert what you need to PNG
  (`tools/capture_view.py`), then delete the `.ppm` files in the same step. Timing runs and flights capture
  no frames unless the task needs images; keep `--capture-every`/`--capture-frames` to the few views you will
  open.
- Profiler output (`profile_sim.py` `dump.csv`, `ds/*.etl`, `.pkl`; 2-3 GB a run): write the findings into the
  notes or todo, then delete the run folder. Keep at most the one run you are still comparing against.
- Logs and `.jsonl` from runs: keep the numbers that matter in the notes, delete the files once a run is
  superseded. Reuse a fixed `--tag` for repeated A/B runs instead of a new timestamp each time.
- One build tree only: `build/` through the presets. Do not create extra build or temp trees (`build-temp`,
  `.local/build-*`); install Python packages into the user site, not under `.local`.
- Budget: `.local` stays under 20 GB. At the end of a task that captured, flew or profiled, run
  `python tools/local_usage.py` (exit code 1 when over; `--prunable` lists what to delete) and remove your own
  finished output.
- Never delete: `.local/tests`, `reference-images`, `worktree-leftovers`, `tree-lod-oak-validation` (CTest
  reference images), `cache`, `city/streets`, source models in `apocalypse` and `polyhaven`, and scripts
  (`*.py`, `*.sh`). Ask before deleting anything else you did not create.

## Git

- Commit only when asked, on the branch that owns the work (no new feature branch unless the user asks):
  `base` is the lean starter engine (blank scenes, animation, cinematics, lighting, physics, particles, UI);
  `terrain` holds terrain, landscape, grass/foliage and all city work (buildings, roads, apocalypse);
  `non-euclidean` holds portals and spatial warps; `mmd` holds the MMD assets (the MMD code is on `base`);
  `main` holds every feature together. Core fixes go on `base` and are merged into the theme branches and
  `main`; never merge `main` or a theme branch into `base` or into another theme branch (user rule,
  2026-12-09).
- Batch: one commit when every requested stage is done, not one per step. Ask before pushing.
- The working tree often carries the user's own uncommitted changes: never revert or reformat them; stage
  only your files.

## Notes and todo (`.md/`)

- `todo.md`: open work as checkboxes. Finished items move to `todo_history.md` (an archive of 5,700+
  lines: search it, never read it whole).
- Topic notes: `engine_notes.md`, `landscape_notes.md`, `landscape_detail_process.md`, `foliage_notes.md`,
  `grass_notes.md`, `city_notes.md`, `road.md` (open road work and progress), `buildings_notes.md`,
  `apocalypse_notes.md`, `impostor_notes.md`.
- Research write-ups: `*_research.md`, `parallel_recording.md`. `ATTRIBUTION.md` is generated, do not edit.
- Open only the file your task needs.

## Components and scene scripts

- Keep reusable mechanics in `Engine/Core/Components`. A component may appear in only one bundled scene and still be reusable; judge its behavior, not its use count.
- Self-contained features built on the base systems (grass today) live in `Engine/Core/Assets/<Name>` (grass: `Engine/Core/Assets/Grass`; moved from `Engine/Core/Features` on 2026-11-18), with the feature's components, renderer helpers and stats together. Base systems (`Components`, `Rendering`, `Scene`, `Runtime`) must not include a feature's folder; they reach a feature through hooks or registered type names. Only the composition points may: `SceneSerializerRegistry.cpp` (register feature components there; the Engine is a static library, so self-registering statics can be dropped by the linker), the applications and editor, and scene scripts. Renderer mechanisms a feature merely uses (vegetation bend capsules, foliage wind, the ground-cover shadow budget) stay in `Rendering`. Per-scene feature state lives with the feature (e.g. `GrassStats`), not on `SceneRenderer`.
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

## Terrain data is authored, not generated (user rule, 2026-11-25)

- The terrain's saved data is the single source of truth. Height-derived data (distant colour map, canopy,
  far grid, rock class) rebuilds from the sculpted/painted surface, so manual edits change it.
- Forests and props are painted with the rule-based paint tool and saved as placements; nothing is generated
  at load. A script may drive the same tool to simulate a user painting.
- A script that changes terrain (heights, erosion, paint, objects, trails) is a one-off authoring step: check
  its result meets the goal, bake it into the saved data (archive, cell files, scene objects), then remove the
  runtime path that produced it.

## Task guides (read the one that matches before starting)

These files are plain Markdown; Claude Code also loads them automatically when matching files are touched.

- Modelling meshes, props, vehicles, found models, Blender scripts: `.claude/rules/modelling-assets.md`
- Shaders (`Engine/Core/Shaders`, material `.hlsl`), especially `Object.hlsl`: `.claude/rules/shaders.md`
- Tests, `.local/tests`, `GameBackendCapture`: `.claude/rules/tests.md`

Step-by-step workflows (Claude Code runs them as `/capture`, `/shader-check`, `/todo-next`; other agents
can read and follow them): `.claude/skills/capture/SKILL.md` (render and look, A/B),
`.claude/skills/shader-check/SKILL.md`, `.claude/skills/todo-next/SKILL.md`.
