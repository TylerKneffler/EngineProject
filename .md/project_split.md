# Project split: engine repository plus one repository per project (started 2026-12-14)

The theme branches (`terrain`, `non-euclidean`, `mmd`, and `main` holding all of them) are replaced by
separate project repositories built on the engine. Decisions (user, 2026-12-14):

- Projects: **LandscapeCity** (terrain, landscape, grass/foliage, city, roads, buildings, apocalypse),
  **NonEuclidean** (portals, spatial warps), **MMD** (MMD assets and the MMD importers). No project holds
  every feature.
- Feature code lives with its project, not in the engine.
- Each project references the engine as a git submodule pinned to an engine commit.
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

LandscapeCity/                    project repository (same shape for NonEuclidean, MMD)
  EngineProject/                  git submodule, pinned engine commit
  LandscapeCity.proj
  CMakeLists.txt, CMakePresets.json
  Assets/                         the project's content (scenes, prefabs, models, terrain data, scripts)
  Engine/                         engine-layout code: added classes and overrides
    Core/Components/Terrain/...   added (only the project has it)
    Core/Rendering/SceneRenderer/Passes/SceneRendering.cpp   override (the engine has this path)
    overrides.json                each override's engine blob hash when it was copied
  tools/, .md/, .local/tests      the project's scripts, notes and tests
```

Asset paths stay as they are: scenes store `Assets/...`, which resolves in the project's `Assets/`
first and falls back to the engine's `Engine/Core/Assets/` (Mesh::ResolveFilePath already does this).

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

### A. Engine (branch `project-split`, worktree `C:/repos/EngineProject-split`)

- [ ] A1. Normalize engine includes to root-relative; configure check for sibling includes. Build.
- [ ] A2. Project `Engine/` overlay in CMake: add/replace sources, include order, merged shaders,
      `overrides.json` staleness warnings, configure summary.
- [ ] A3. Engine content: `base` plus the generic work main gained after the 2026-12-09 sync (lighting,
      core fixes, editor performance, controller, glass; changes identical in every theme branch).
- [ ] A4. MMD importers out of the engine: an importer registration hook so the MMD project only adds
      files.
- [ ] A5. Template and README: project layout, the `Engine/` folder, submodule.

### B. Projects (each: fresh repo, submodule, content, `Engine/` folder, builds, capture check)

- [ ] B1. MMD (smallest; proves the mechanism): importers, MMD assets and scenes.
- [ ] B2. NonEuclidean: 23 added files, 89 overrides from `non-euclidean`, portal scenes and scripts.
- [ ] B3. LandscapeCity: 116 added files and ~50 overrides from `terrain`, plus main's city work after
      2026-12-09 (bridges, tunnels, outskirts, apocalypse buildings, impostors), 8.6 GB of LFS assets,
      tools, notes, tests.

### C. Finish

- [ ] C1. Engine repository: `main` holds the engine only; theme branches archived (tags), AGENTS.md and
      notes per repository.
- [ ] C2. GitHub: create the three repositories, push (asked first).

## Open points

- LFS: LandscapeCity's 8.6 GB of LFS objects are pushed again into a new repository; GitHub counts LFS
  storage per repository, so the account holds them twice until the old branches' objects are gone.
- Uncommitted lighting work on `main` (SSR, motion blur, focus, bokeh; todo.md "Screen-space ray tracing")
  goes into the engine (A3); its captures are still to run.
