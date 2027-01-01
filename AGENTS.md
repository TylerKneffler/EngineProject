# Agent instructions

C++17 game engine with an editor for Windows x64 (DX11, DX12, Vulkan; scene editor, C++ scene scripts). Games
export to Windows, Linux, Web and Android (`Renderers/WebGPU` draws the web). Larger work lives in project repositories that build against this checkout (see Projects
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

## Driving the editor from a terminal

- `build/RelWithDebInfo/engine.exe` (built with `Editor`; on the PATH in the editor's Terminal panel) runs commands in
  an open editor: `engine help`, `engine help <command>`, `engine help --json`. Start one with
  `engine editor open --background [--scene <file>] [--renderer <api>] [--device <gpu>]`, check with `engine status` and `engine problems --errors --fail`.
- Useful for checks: `scene open`, `play start` / `play step --frames N --keys W` / `play stop`, `settings get|set`,
  `object find|get|set`, `component get|set|run`, `capture scene <file>`, `capture compare <a> <b>`, `scene changes`,
  `edit undo`, `log --since <cursor>`, `build scripts`, `build test <name>`. `--json` adds data and the log; exit codes: 0 done,
  1 failed, 2 wrong usage, 3 no editor, 4 timed out.
- `impostor bake` and `foliage` (crown lighting, level coverage, card crowns, crown table) finish tree models;
  `tool list|run` has the Python generators in the engine's and the open project's `tools/`.
- Long work is a job (`job list|wait|cancel`); `--headless` runs a command without a window or an open editor. Edit with
  `terrain`, `path`, `decal`, `animation`, `mesh` and `skeleton` (bones, weights; unpack a linked prefab instance or open
  the prefab first); `ui` and `layout` drive the window by label, for testing the UI
  and for what has no command. `ENGINE_EDITOR_PROFILE_LAYOUT=<file>` keeps the user's panel layout out of it.
- The editor's UI is the engine's own, Base UI (`.md/base_ui.md`). Editor code calls `Gui::` (`Core/UI/Gui/Gui.h`), not the
  toolkit in `Core/UI/Kit`.
- `engine run <file>` runs a list of commands, one a line, and stops at the first failure (`--keep-going`: runs the rest).
  With `--headless` one unseen editor runs them all.
- After an engine change, `engine build --restart --background` (`--save` or `--discard` for unsaved changes) closes the
  editor, builds it and opens it again with the same scene; after a failed build the old one returns and the errors are in
  the answer. Scene scripts reload by themselves (`build scripts`). Without an open editor it builds and opens one.
- The loop for a change: edit, `build --restart`, `scene open`, `play step`, `capture scene`, then look at the image and
  check `problems --errors --fail`.
- Close only an editor you started (`engine editor close --discard`); the user's may have unsaved changes. With
  several open, pass `--instance <process id>`.
- A new editor feature gets a command in `Engine/Editor/Commands` (`RegisterEditorCommand`; a project registers its own
  in `ProjectEditorExtensions.cpp`), calling the same function as its button or shortcut.
  One that uses the mouse shows it with the red dot: `ShowPointer` for a view, else `EditorState::GetCommandPointer`.

### Logs and helper commands (user rule, 2026-12-16)

- When you add a command or feature, also add the logs and helper commands that make it usable without looking at the
  window, where they make sense: what it did and to which file or object, why it failed and what to do next, a way to
  list or read what it changes (`list`, `get`, `status`), and one to wait for or cancel long work.
- Log to the Console (`ConsoleView::AddLog`) with a `[Topic]` prefix; warnings and errors reach `engine problems` by
  their level. Log outcomes, not every frame, and add no helper that nothing would use.

## Check scenes and captures

- Check rendering changes in these scenes: `Scenes/Showcases/lighting_showcase.scene` (lights, shadows,
  materials), `Scenes/Showcases/animation_showcase.scene` (skinned animation),
  `Scenes/Showcases/particle_showcase.scene` (particles), `Scenes/Showcases/sprite_showcase.scene` (2D sprites),
  `Scenes/terrain/landscape_demo.scene` (terrain, grass,
  trails, water, forests at every LOD) with `--viewpoint ForestEdge`, `Vista` or `Trail`.
- `engine capture` waits until terrain, trees and textures have loaded and fails if they have not (`--load-seconds`);
  never guess a wait with `--frames`: loading runs by the clock, not by frames. `engine wait --loaded` waits without a
  capture, `engine status` shows what is left. GameBackendCapture still needs a long `--warmup`: too short a one shows
  missing trees and hills.
- Run captures on Vulkan (`--renderer Vulkan`, GameBackendCapture: `--backend vulkan`). DX11 recompiles `Object.hlsl` with fxc at startup (minutes per entry
  point after a shader edit) and looks hung at "loading scene".
- When working through `.md/todo.md`, prefer implementable feature items over perf/profiling items.

## Verifying a change

- Build the touched targets and run the matching tests in `.local/tests` (see the tests guide).
- Visual changes: capture one of the scenes above with `engine capture` in a headless editor and look at the image
  (`.claude/skills/capture/SKILL.md`; `GameBackendCapture` for what only the game does). Say what you could not check.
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
- Never delete, here or in a project's `.local`: `tests`, `reference-images`, `worktree-leftovers`, `cache`,
  LandscapeCity's `city/streets`, `apocalypse` and `polyhaven` (source models), and scripts (`*.py`, `*.sh`). Ask before deleting anything else you did not create.

## Git

- Commit only when asked. Batch: one commit when every requested stage is done, not one per step. Ask
  before pushing.
- The working tree often carries the user's own uncommitted changes: never revert or reformat them; stage
  only your files.

## Projects (user decision, 2026-12-14)

- LandscapeCity (landscape content, city, apocalypse), NonEuclidean (portals, spatial warps), MMD (characters,
  dances; the PMX/VMD importers are in the engine), CardGame (village-building card battler) and FPS (first
  person shooter) are separate repositories named `EngineProject-<Name>` (checked out beside this repository). Each has its own `Assets/` and an `Engine/` overlay that replaces or adds engine
  files at the same path (README, "Projects in their own repositories").
- The landscaping base is in the engine (user decision, 2026-12-16): terrain, its streaming, volume and paint
  tools, object layers, decals and impostors. Grass (with GPU blades and vegetation bending) and trails are asset
  features here (`Engine/Core/Assets/Grass`, `Assets/Trails`), with `landscape_demo.scene` and what it uses (user
  decision the same day). Roads, water bodies and the city are project code in LandscapeCity.
  A class only one feature uses does not go in the engine: the engine gets a hook, the project the class.
- A project connects through `Core/ProjectEngineExtensions.cpp` and `Editor/ProjectEditorExtensions.cpp` in its
  overlay (README, "Extension points"). Engine code must not name a project's classes.
- Engine changes that a project needs go here first. A generic fix or feature found in a project's overlay
  belongs in the engine; prefer adding an extension point (registration, hook, CMake list) over growing a
  project's overlay.
- Keep includes rooted at `Engine/` (`"Core/Scene/Scene.h"`): an overlay only replaces a header that is
  included by that path. `python tools/normalize_engine_includes.py --check Engine` must report 0.
- The projects share this checkout: `<EngineDirectory>` in each `.proj` is `../EngineProject` (user decision,
  2026-12-15; no submodules). They build against it as it is, uncommitted work included: after changing a
  file a project overrides, run `python ../EngineProject/tools/engine_override.py status` in that project, merge the
  stale files, and set its `<EngineCommit>` once it builds.

## Notes and todo (`.md/`)

- `todo.md`: open engine work as checkboxes. Remove an item when it is finished; git has the history. Project
  work is tracked in each project's own `.md/`.
- `base_ui.md` (the editor's and the games' UI) and `physics.md` (3D physics): how they work and are tested.
- Keep no finished plans, run logs or research in `.md/`: what still holds goes into the notes or the code.
- Open only the file your task needs.

## Components and scene scripts

- Keep reusable mechanics in `Engine/Core/Components`. A component may appear in only one bundled scene and still be reusable; judge its behavior, not its use count.
- Self-contained features built on the base systems (grass, trails) live in `Assets/<Name>`, with the feature's components, renderer helpers and stats together. In the engine such a folder has a `feature.cmake`; a project compiles only the ones in its `ENGINE_PROJECT_ASSET_FEATURES` (README, "Asset features"). Base systems (`Components`, `Rendering`, `Scene`, `Runtime`) must not include a feature's folder; they reach a feature through hooks or registered type names. Only the composition points may: `SceneSerializerRegistry.cpp` (register feature components there; the Engine is a static library, so self-registering statics can be dropped by the linker), the applications and editor, and scene scripts. Renderer mechanisms a feature merely uses (`GpuInstanceGenerator`, `VertexBendData`, foliage wind, the ground-cover shadow budget) stay in `Rendering`. Per-scene feature state lives with the feature (e.g. `GrassStats`), not on `SceneRenderer`.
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
