# Todo

## Engine command interface (planned 2026-12-16)

Anything the editor can do can also be done with a typed command: from a terminal against a running editor, or
headless. People, scripts and AI agents use the same commands. Comes before porting the Python tools to C++, so
each port becomes one command shared by its window and the terminal.

Design:
- One C++ command registry: name, typed arguments, help, result, flags (needs a window, changes data). It grows
  from the names in `EditorKeyBindings.cpp` (`edit.undo`, `build.play`), so shortcut, menu item and command run the
  same code. Projects register their own commands through the extension hooks.
- `engine` terminal program: talks to a running editor over a named pipe (JSON, same Windows user only, no network
  port), or runs alone with `--headless` (two modes: no graphics, or a graphics device without a window). The
  editor's Terminal panel can run it; no new console panel.
- Every command: `--json`, exit code, clear error. Long jobs: job id, progress, wait, cancel. Several open editors:
  `engine status` lists them, `--instance` picks one.
- Edits use the inspector's undo and unsaved-changes path, on the main thread between frames (check both in code).
- Commands that overwrite or delete need `--yes`. Commands that open a Windows file dialog in the editor take a path.
- Defaults, not confirmed by the user: a command that would lose unsaved changes fails without `--save` or
  `--discard`; development builds accept commands unless a setting turns it off.
- Every stage adds supplementary logs and helper commands where they make sense (user rule, 2026-12-16; AGENTS.md,
  "Logs and helper commands").
- Stage 1 is done (todo_history.md, 2026-12-16): registry and pipe in `Engine/Core/Commands`, editor commands in
  `Engine/Editor/Commands`, the program in `Engine/Tools/EngineCli.cpp`.
- Stage 2 is done (todo_history.md, 2026-12-16): object, component, prefab, asset, material, view, capture, preview,
  edit history. Components declare their inspector buttons with `GetActions()`.
- Stages 3 to 5 are done (todo_history.md, 2026-12-16): jobs and `--headless`, the UI as a person uses it, and terrain,
  path, decal, animation and mesh editing as data.
- Stage 6 is done (todo_history.md, 2026-12-16): `engine run`, `engine build --restart` and the agent guide.

### Left over
- [ ] Remove the editor's `--import-model` once LandscapeCity's `tools/apocalypse_zombies.py` uses `engine import asset`.
- [ ] Reflection probe capture in the editor on DX11 and DX12: the views do not hand over scene depth and colour (it
  works on Vulkan; the error says so).
- [ ] DX11 editor on the Intel GPU: crash in the driver's `igc64.dll` soon after loading; objects draw flat orange before.
- [ ] Say so, or refuse, when the Skeleton panel or `object create --parent` changes a linked prefab instance: the scene
  does not keep those changes (the `skeleton` commands refuse).
- [ ] Skeleton mode: entering it in prefab mode can add an empty undo step; `skeleton bind`, `save`, undo and redo point
  back at the old mesh file.
- [ ] `editor open --scene Assets/...` (relative) is not found in the Engine Sandbox.
- [ ] The panel's weight brush stops at split vertices, the command's crosses them: use one (user decides).

### Stage 7: Python tools to C++
- [ ] `bake_octahedral_impostors.py` (first: the editor needs Python and numpy for it, and its view math is kept in
  step with the shader by hand).
- [ ] From LandscapeCity: `cook_foliage_lighting.py` (the foliage shading reads its data), `measure_tree_crowns.py`
  (`TerrainManager` reads its table), then `match_lod_coverage.py` and `bake_card_crowns.py`.
- [ ] Tools > Asset generators also lists the open project's `tools/` folder (it reads only the engine's).

Not planned: network access, macOS and Linux, commands in shipped games, recording user sessions, an MCP server (the
terminal program has been enough).
