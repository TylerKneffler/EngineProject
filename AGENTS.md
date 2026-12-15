# Agent instructions

C++17 game engine and editor for Windows x64 (DX11, DX12 and Vulkan renderers, scene editor, C++ scene
scripts). Larger work lives in project repositories that use this engine as a submodule (see Projects
below). `README.md` covers the user-facing build;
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

- Check rendering changes in these scenes: `Scenes/Showcases/lighting_showcase.scene` (lights, shadows,
  materials), `Scenes/Showcases/animation_showcase.scene` (skinned animation),
  `Scenes/Showcases/particle_showcase.scene` (particles).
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

- Commit only when asked. Batch: one commit when every requested stage is done, not one per step. Ask
  before pushing.
- The working tree often carries the user's own uncommitted changes: never revert or reformat them; stage
  only your files.

## Projects (user decision, 2026-12-14)

- LandscapeCity (terrain, landscape, grass/foliage, city, apocalypse), NonEuclidean (portals, spatial
  warps) and MMD (PMX/VMD import, dances) are separate repositories named `EngineProject-<Name>`
  (checked out beside this repository). Each holds this engine as the
  `EngineProject` submodule, its own `Assets/`, and an `Engine/` overlay that replaces or adds engine
  files at the same path (README, "Projects in their own repositories").
- Engine changes that a project needs go here first. A generic fix or feature found in a project's overlay
  belongs in the engine; prefer adding an extension point (registration, hook, CMake list) over growing a
  project's overlay.
- Keep includes rooted at `Engine/` (`"Core/Scene/Scene.h"`): an overlay only replaces a header that is
  included by that path. `python tools/normalize_engine_includes.py --check Engine` must report 0.
- A project's submodule shows only the files listed in `cmake/submodule-files.txt` (sparse checkout, applied
  when the project is configured). When every project's build needs another engine file, add it there; a
  file only one project's tools need goes in that project's `ENGINE_SUBMODULE_EXTRA_FILES` (`CMakeLists.txt`).
- Building a project against an engine checkout: configure the project with
  `-DENGINE_SOURCE_DIR=<this checkout>`.

## Notes and todo (`.md/`)

- `todo.md`: open engine work as checkboxes. Finished items move to `todo_history.md` (search it, never
  read it whole). Project work is tracked in each project's own `.md/`.
- `ATTRIBUTION.md` is generated, do not edit.
- Open only the file your task needs.

## Components and scene scripts

- Keep reusable mechanics in `Engine/Core/Components`. A component may appear in only one bundled scene and still be reusable; judge its behavior, not its use count.
- Self-contained features built on the base systems (grass, in the LandscapeCity project) live in `Assets/<Name>`, with the feature's components, renderer helpers and stats together. Base systems (`Components`, `Rendering`, `Scene`, `Runtime`) must not include a feature's folder; they reach a feature through hooks or registered type names. Only the composition points may: `SceneSerializerRegistry.cpp` (register feature components there; the Engine is a static library, so self-registering statics can be dropped by the linker), the applications and editor, and scene scripts. Renderer mechanisms a feature merely uses (vegetation bend capsules, foliage wind, the ground-cover shadow budget) stay in `Rendering`. Per-scene feature state lives with the feature (e.g. `GrassStats`), not on `SceneRenderer`.
- Content such as asset paths and tuned presets belongs to scene scripts, not engine code (for example a scene script that sets a component's tuned values).
- Put scene-specific timing, animation-to-IK transitions, object choreography, and demo triggers in `Engine/Core/Assets/Scripts`, grouped by feature.
- Preserve compatibility components such as `CameraTrack` when they maintain serialized scene behavior, even if only one bundled asset uses them.

## Editor-first content and settings (user rule, 2026-11-25)

- Every change to content or a scene must be something a user could also make by hand in the editor. A script or
  tool may do it today (e.g. a `tools/` script or a scene script), but the result is ordinary,
  serialized scene data (objects, components, properties, assets) that the editor shows and edits, not state
  that only exists while the script runs.
- Every setting or tunable parameter (distances, densities, strengths, thresholds, toggles) is reachable as a
  scene setting, a project setting or an object/component property, saved with the scene or project and shown
  in the inspector. No magic numbers in code for things a user would tune; a code constant is fine only as the
  property's default.
- Environment variables (`ENGINE_*`) are for A/B runs, debugging and captures only. They may override a
  property for a run, never be the only way to set it.

## Task guides (read the one that matches before starting)

These files are plain Markdown; Claude Code also loads them automatically when matching files are touched.

- Modelling meshes, props, vehicles, found models, Blender scripts: `.claude/rules/modelling-assets.md`
- Shaders (`Engine/Core/Shaders`, material `.hlsl`), especially `Object.hlsl`: `.claude/rules/shaders.md`
- Tests, `.local/tests`, `GameBackendCapture`: `.claude/rules/tests.md`

Step-by-step workflows (Claude Code runs them as `/capture`, `/shader-check`, `/todo-next`; other agents
can read and follow them): `.claude/skills/capture/SKILL.md` (render and look, A/B),
`.claude/skills/shader-check/SKILL.md`, `.claude/skills/todo-next/SKILL.md`.
