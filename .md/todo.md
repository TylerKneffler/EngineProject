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
- [ ] Vulkan culls instances one batch at a time (`gpu_instance_cull_ms` 5.9 ms against 0.2 ms on DX12 in the landscape
  flight, 2026-12-16): the job tables (`InstanceCullJobs.hlsl`) need `SupportsComputeArenaBinding`, DX12 only. It is
  nearly all of Vulkan's gap (median 16.0 against 9.9 ms).

- [ ] Impostor sun shading (`Impostor.sunShading`, off; built 2026-12-16): four numbers a texel (`_Octa_Sun.ktx2`)
  match an exact shadow bake to 1-4 of 255, so no six-way lighting. No shipped tree uses it. Its pictures were
  stretched sideways (headless captures used the panel's shape, fixed the same day): compare again. Not run on
  DX11/DX12; NonEuclidean's `ObjectSurface.hlsli`, `ObjectPrepass.hlsli` and `SceneRendering.cpp` overrides need a merge.
- [ ] Trees and props as LOD0, then impostor at 50 m (in `landscape_demo.scene` and the Woodland prefabs, 2026-12-16).
  FlightTourLow, DX12, RTX 4090, 1920x1080, median / p95: before 9.64 / 13.2 ms, trees 7.66 / 10.9, with props
  7.51 / 11.3. Open: the switch in motion, the fallen log seen end-on, quads cut to the tree (it fills 11-23 % of
  its square). LandscapeCity scenes that use the tree prefabs change too.
- [ ] Distant grass as five sheets that follow the ground (`GrassField::sheetLayers`, `GrassSheet.hlsl`,
  `tools/generate_grass_sheet.py`; layer "Procedural distant grass" in `landscape_demo.scene`, 30 to 380 m, in place of
  "Procedural far grass", 55 to 200 m). Flight 7.80 / 11.5 ms against 7.51 / 11.3: grass reaches twice as far for about
  0.3 ms, not faster. Open: look in motion, wind on the sheets (`windStrength` 0), Vulkan and DX11 in the game.
  Tried and dropped: upright side-view strips (read as rows of logs), three sheets (7.74 ms, flatter look), sheets
  drawn last (no change), hiding impostors that are nearly covered (4 % fewer drawn, GPU time the same),
  `TerrainManager.virtualTexture` in this scene (0.15 ms less GPU, p99 worse, blurred ground by the feet).
- [ ] Scene View drawn as the game camera does ("Game performance", on by default; 2026-12-16): far trees, impostors and
  shared blocks, occlusion culling, clicks on impostors (`ImpostorPick`), `view display --impostors` borders. 1280x720,
  DX12, RTX 4090, raised view of `landscape_demo.scene`: 169-182 fps at `editorRadius` 3, 131 at 6 (the scene's setting since 2026-12-17), 80 at 10 (main
  thread 5.0-5.4, 7.1, 11.4 ms: the cells cost CPU, not GPU); 103 with the option off. Open: why off is that slow, the
  editor's CPU time per cell, dragging with the mouse (tested through `object set`), NonEuclidean's overrides.
- [ ] Ground past the grass (`GrassField::groundColorScale`, set to match the sheets in `landscape_demo.scene`; 2026-12-16).
  Height blends fade to plain weights where a pixel cannot show them (`ObjectSurface.hlsli`), and impostors cast
  shadows to their layer's distance, not `foliageCasterDistance`. Flight 8.13 ms median against 7.80. Open: other
  times of day.

Not planned: network access, macOS and Linux, commands in shipped games, recording user sessions, an MCP server (the
terminal program has been enough).
