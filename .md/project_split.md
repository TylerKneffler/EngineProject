# Project split: engine repository plus one repository per project (2026-12-14, complete)

Complete (user, 2026-12-14): all three project editors build and open from the new layout. Leftovers are in
`todo.md`, "Project split leftovers".

Changed 2026-12-15 (user): the projects share one engine checkout, named in their `.proj`, instead of each
having the engine as a submodule ("The shared engine" below).

Changed 2026-12-16 (user): the landscaping base (terrain, streaming, paint tools, impostors, decals)
moved from LandscapeCity into the engine ("Landscaping in the engine" below).

The theme branches (`terrain`, `non-euclidean`, `mmd`, and `main` holding all of them) are replaced by
separate project repositories built on the engine. Decisions (user, 2026-12-14):

- Projects: **LandscapeCity** (terrain, landscape, grass/foliage, city, roads, buildings, apocalypse),
  **NonEuclidean** (portals, spatial warps), **MMD** (MMD assets; its importers moved back into the engine
  on 2026-12-15). No project holds every feature.
- Feature code lives with its project, not in the engine (except the landscaping base since 2026-12-16).
- Each project uses the engine checkout its `.proj` names; the three projects share `../EngineProject`
  (2026-12-15; first a git submodule pinned to an engine commit).
- Project repositories start fresh (no history); this repository keeps its history as the engine.
- New GitHub repositories may be created by Claude (private; pushes still asked first, AGENTS.md).
- Project engine code goes in the project's `Engine/` folder from the start, laid out like the engine's
  `Engine/` folder: a file at a path the engine also has **overrides** it, any other file is **added**
  to the project's build of the engine.

## Layout

```
EngineProject/                    engine repository (this one)
  Engine/Core, Engine/Editor ...  the lean engine (what `base` held, plus generic engine work)
  Engine/Core/Assets/             built-in assets every project can use (fallback for Assets/...)
  ProjectTemplate/                what the Project Hub generates

EngineProject-LandscapeCity/      project repository, beside the engine (same shape for NonEuclidean, MMD)
  LandscapeCity.proj              settings; <EngineDirectory> names the engine checkout
  CMakeLists.txt, CMakePresets.json
  Assets/                         the project's content (scenes, prefabs, models, terrain data, scripts)
  Engine/                         engine-layout code: added classes and overrides (MMD has none)
    Core/Components/Terrain/...   added (only the project has it)
    Core/Rendering/SceneRenderer/Passes/SceneRendering.cpp   override (the engine has this path)
    overrides.json                each override's engine blob hash when it was copied
  tools/, .md/, .local/tests      the project's scripts, notes and tests
```

Asset paths stay as they are: scenes store `Assets/...`, which resolves in the project's `Assets/`
first and falls back to the engine's `Engine/Core/Assets/` (Mesh::ResolveFilePath already does this).

## The shared engine

All four checkouts sit side by side in `C:/repos/EngineProject/`; no project folder contains a copy of the
engine. Three settings in each `.proj` describe the engine:

- `<EngineDirectory>`: the engine folder, relative to the project or absolute (`../EngineProject`).
- `<EngineRepository>`: the URL to clone it from.
- `<EngineCommit>`: the engine commit the project was last tested with. It is a record, not a pin: nothing
  checks it out.

The project's CMakeLists reads them. When the engine folder is missing, configure stops and prints the
`git clone` command and the tested commit.

A project builds against the shared checkout as it is, uncommitted work included, so an engine change reaches
every project at its next build. After changing an engine file that a project overrides, run
`python ../EngineProject/tools/engine_override.py status` in that project, merge the stale files, and set its
`<EngineCommit>` once it builds.

A checkout from before 2026-12-15 keeps its old `EngineProject/` folder after pulling, because git leaves a
removed submodule on disk (it shows as untracked). Check it for unpushed work, delete it, and configure again.

## How the project's `Engine/` folder builds

The project's CMakeLists adds the engine with `add_subdirectory`, so every project compiles its own copy of
the `Engine` library and applications. With `ENGINE_PROJECT_DIR` set, the engine's CMake:

1. Lists the project's `Engine/` sources. One whose relative path exists in the engine replaces that
   engine source in the target; any other is added.
2. Puts the project's `Engine/` include directory before the engine's, so an overriding header wins for
   every file that includes it. This needs every engine include to be root-relative
   (`#include "Core/Scene/Scene.h"`), never sibling-relative (`"Scene.h"`) or `../`: a quoted include
   first searches the including file's own folder and would find the engine's copy. The engine's includes
   are normalized once (step A1) and a configure check rejects new sibling includes.
3. Builds a merged shader tree in the build folder (engine shaders, then the project's `Engine/Core/Shaders`
   over them); Vulkan compiles from it and DX11/DX12 load it at runtime.
4. Prints the overrides at configure time and warns for each one whose engine file changed since it was
   copied (hash in `overrides.json`): an override is a full copy and misses engine fixes until merged by
   hand.

Overrides are the cost of keeping feature code out of the engine; where a project overrides a large engine
file only to call into its feature, a hook in the engine (a registry or callback) is the better long-term
shape. Candidates are listed per project below as they come up.

## Stages

The stages and the progress below record the split as it was done on 2026-12-14, submodules included.

### A. Engine (branch `project-split`, worktree `C:/repos/EngineProject-split`)

- [x] A1. Normalize engine includes to root-relative; configure check for sibling includes. Build.
- [x] A2. Project `Engine/` overlay in CMake: add/replace sources, include order, merged shaders,
      `overrides.json` staleness warnings, configure summary.
- [x] A3. Engine content: `base` plus the generic work main gained after the 2026-12-09 sync (lighting,
      core fixes, editor performance, controller, glass; changes identical in every theme branch).
- [x] A4. MMD importers out of the engine: an importer registration hook so the MMD project only adds
      files.
- [x] A5. Template and README: project layout, the `Engine/` folder, submodule.

### B. Projects (each: fresh repo, submodule, content, `Engine/` folder, builds, capture check)

- [x] B1. MMD (smallest; proves the mechanism): importers, MMD assets and scenes.
- [x] B2. NonEuclidean: 23 added files, 89 overrides from `non-euclidean`, portal scenes and scripts.
- [x] B3. LandscapeCity: 116 added files and ~50 overrides from `terrain`, plus main's city work after
      2026-12-09 (bridges, tunnels, outskirts, apocalypse buildings, impostors), 8.6 GB of LFS assets,
      tools, notes, tests.

### C. Finish

- [x] C1. Engine repository: `main` holds the engine only; theme branches archived (tags), AGENTS.md and
      notes per repository.
- [x] C2. GitHub: create the three repositories, push (asked first).

## Progress (2026-12-14)

Engine: `project-split` (d6d0408c8) merged into `main` as its whole tree (a4e3f8658); the old branches are
tagged `archive/main-all-features`, `archive/terrain`, `archive/non-euclidean`, `archive/mmd`, `archive/base`.
Projects (user, 2026-12-14: repositories named `EngineProject-<Name>`): `C:/repos/EngineProject-MMD`,
`C:/repos/EngineProject-NonEuclidean`, `C:/repos/EngineProject-LandscapeCity`, each a git repository with
the engine as the `EngineProject` submodule (until 2026-12-15) and its own `build/` tree. The old worktrees
(`EngineProject-step3-9` ... `-step7`, `-city4`, `-city10c`; merged, untouched since 11-30) were removed with
their branches; city4's `.local/city` and `.local/cache` files missing from main's `.local` were copied first.

- Engine:
  - Includes normalized (`tools/normalize_engine_includes.py`, `--check` reports 0).
  - Overlay CMake (`cmake/ProjectOverlay.cmake`, `cmake/MergeShaders.cmake`) and
    `tools/engine_override.py`.
  - Lighting work (198669f58..65b1f546e) and the shared core from `mmd` (`SpatialUpdate.h`) ported.
  - MMD code out of the engine behind `ImportExtensions` and `AnimationPrefabBinder`.
  - `FirstPersonController`, `PathCamera`, `PerformanceOverlayView` and `Rotate` moved from the asset
    scripts to `Engine/Core/Components/{Controllers,Utilities}`, registered in `SceneSerializerRegistry`,
    so every project has them.
  - Executables land in `build/<config>/` in project builds too.
  - Vulkan compute shaders of a project: `ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS`.
  - `tools/project_asset_paths.py` rewrites engine-rooted asset paths in moved content.
  - README section "Projects in their own repositories"; AGENTS.md describes projects instead of branches.
  - Editor, Game and GameBackendCapture build.
- MMD:
  - 12 added files and 1 override (`Editor/ProjectEditorExtensions.cpp`). Moved back into the engine on
    2026-12-15 (`MmdImportFormats.cpp` registers them); the project has no overlay now.
  - Content paths rewritten (424).
  - The mmd.scene capture matches main's build. The character renders white and T-posed in both, so this
    was already true on main.
  - `mmd_fbx.scene` and `dancing_mmd.json` point at a `Mococo Dance` prefab and `Mococo Abyssgard/` clips
    that were never committed (already dangling on origin/mmd).
- NonEuclidean:
  - 22 added files and 78 overrides (6 comment-only overrides dropped; the EditorApplication override was
    only a registration the script does itself).
  - The 15 portal and spatial scenes with their scripts.
  - Builds. The portal_traversal_demo capture matches main's build.
- LandscapeCity:
  - 140 added files and 72 overrides from `origin/terrain`, which already holds main's city work (merged
    12-14).
  - The controller changes were merged onto the moved components; `PathCameraPoint` is registered in the
    overlay registry.
  - 7,024 content files (4.67 GiB) copied, with 10,778 paths rewritten to `Assets/`.
  - 96 Python tools moved into `tools/` with their paths rewritten (not run yet).
  - 17 notes moved into `.md/`.
  - Glass (Material, ObjectSurface) stays in this overlay for now; candidate for the engine.
  - Startup hung in `ProjectLoader`: the asset-manifest regex backtracked on the 28-40 MB city scenes.
    Fixed in the engine (linear scanner, text formats only); road_test and landscape_demo (ForestEdge)
    captures render correctly.
- GitHub (2026-12-14): `TylerKneffler/EngineProject` (made private) and the three project repositories
  (private) pushed.

Overlay size, for the extension-point candidates: NonEuclidean replaces 78 engine files, because portal
hooks run through physics, scene, renderer and shaders. That is the largest maintenance cost of the split.

The capture tool moved from `.local/tests` to `tools/GameBackendCapture/`. The project checkouts now sit
beside this repository (`C:/repos/EngineProject/`).

Submodules replaced (2026-12-15): engine afc7b1d7e and one commit in each project. The submodule trimming
(`cmake/TrimSubmodule.cmake`, `cmake/submodule-files.txt`) is removed, and new projects from `ProjectTemplate/`
read `<EngineDirectory>` the same way.

## Landscaping in the engine (2026-12-16)

- Moved from LandscapeCity's overlay: terrain components with cell streaming, the volume terrain,
  far tiles, object layers, brushes, paint and stamp tools, the landscape generator (editor window and
  `engine landscape generate`), `Impostor` with its bake window and `tools/bake_octahedral_impostors.py`, `Decal`,
  and the renderer and shader changes they need.
- Project code in LandscapeCity (user: single-use features are not engine components): roads (`Assets/Roads`),
  `WaterBody` (`Assets/Water`), static terrain batches and the city (buildings, interiors) in its overlay.
- Later that day `landscape_demo.scene` moved here as the landscaping's test scene, with the assets it names
  (834 files, 670 MB). The grass and trails it uses came along as asset features (`Engine/Core/Assets/Grass`,
  `Assets/Trails`; README), not as engine components. LandscapeCity compiles them from here.
- They connect through extension points (README): `EngineExtensions` (component types, content preparers,
  scene settings, foliage shaders, vertex bending), `TerrainGroundOverlay` (trails and roads),
  `GpuInstanceGenerator` (grass blades), `TerrainCellContent` (buildings streamed with cells),
  `EditorExtensions` (Scene View tools, Create entries, path joints).
- LandscapeCity's overlay went from 70 overrides to 10.
- Two defaults changed so the engine's own look stays as it was: the still-image TAA settings are neutral and
  `TerrainManager::volumeRockMaterial` is empty. LandscapeCity sets both, in its `.proj` and its scenes.
