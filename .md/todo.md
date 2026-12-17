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
- Stage 7 and the items left over from stages 1 to 6 are done (todo_history.md, 2026-12-16).

### Left over
- [ ] DX11 draws `landscape_demo.scene` far darker than DX12 and Vulkan (mean 38/49/38 against 94/106/62, as if the sun
  were missing; the same on NVIDIA and Intel). The three showcase scenes match.

Not planned: network access, macOS and Linux, commands in shipped games, recording user sessions, an MCP server (the
terminal program has been enough).
