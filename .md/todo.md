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

### Left over from stages 3 to 5
- [ ] Remove the `.exe` tools and the editor's `--import-model` and `--bind-motion`, which commands replace now (user
  decides when).
- [ ] Commands for skeleton bones, texture painting and weight painting and mirroring.
- [ ] `terrain bake` as a job: it blocks the editor, as its button does.
- [ ] Test what was not: cancelling a lighting bake, a successful probe bake, `tool run texture-cook` and `prop-cook`,
  `animation constraints` on a rig that has some, DX11.

Older bugs found on the way:
- [ ] Undo of repeated strokes on one sculpted terrain cell: with a `cellDataDirectory`, undo restores which cells are
  sculpted, not their heights.
- [ ] Exporting a game from a new project fails: three engine material shaders include `Object.hlsl` by a relative path.
- [ ] Undo puts the Scene View's camera back where it was at the restored step.
- [ ] In the Engine Sandbox, a terrain bake lands in `Assets/` at the repository root.

### Stage 6: agents and scripts
Done when an agent edits code, rebuilds and checks the result alone.
- [ ] `engine run <file>`: a list of commands, stopping at the first error.
- [ ] `engine build --restart` for engine changes (scripts already hot-reload): save, close, build, reopen the scene.
- [ ] Agent guide in `AGENTS.md`, and the capture skill moved to `engine capture`.
- [ ] MCP server over the same registry, only if the terminal program turns out not to be enough.

### Stage 7: Python tools to C++
- [ ] `bake_octahedral_impostors.py` (first: the editor needs Python and numpy for it, and its view math is kept in
  step with the shader by hand).
- [ ] From LandscapeCity: `cook_foliage_lighting.py` (the foliage shading reads its data), `measure_tree_crowns.py`
  (`TerrainManager` reads its table), then `match_lod_coverage.py` and `bake_card_crowns.py`.
- [ ] Tools > Asset generators also lists the open project's `tools/` folder (it reads only the engine's).

Not planned: network access, macOS and Linux, commands in shipped games, recording user sessions.
